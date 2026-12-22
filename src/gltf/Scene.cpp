#include "osgx/Warnings.hpp"

OSGX_DISABLE_WARNINGS

#include "tiny_gltf_v3.h"

OSGX_ENABLE_WARNINGS

#include "Scene.hpp"
#include "Accessor.hpp"
#include "Animation.hpp"
#include "Log.hpp"
#include "Material.hpp"
#include "Mesh.hpp"
#include "Skin.hpp"
#include "Texture.hpp"
#include "tg3_util.hpp"

#include "osgx/Light.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/CullFace>
#include <osg/FrontFace>
#include <osg/MatrixTransform>
#include <osg/observer_ptr>
#include <osg/ref_ptr>

#include <osgDB/Options>

OSGX_ENABLE_WARNINGS

#include <cstddef>
#include <cstdint>
#include <vector>

namespace osgx::gltf::detail {

namespace {

// The determinant of a matrix's upper-left 3x3 (its linear part); negative means it mirrors
double determinant3x3(const osg::Matrixd& m) {
	return
		m(0, 0) * (m(1, 1) * m(2, 2) - m(1, 2) * m(2, 1)) -
		m(0, 1) * (m(1, 0) * m(2, 2) - m(1, 2) * m(2, 0)) +
		m(0, 2) * (m(1, 0) * m(2, 1) - m(1, 1) * m(2, 0))
	;
}

}

class SceneBuilder {
public:
	SceneBuilder(
		const tg3_model& model,
		const std::string& referrer,
		const osgDB::Options* readOptions,
		TextureCache* textureCache,
		const Reader::ProgressCallback& progress
	):
	_model(model),
	_readOptions(readOptions),
	_textureLoader(model, referrer, readOptions, textureCache),
	_materialBuilder(model, referrer, readOptions, _textureLoader),
	_progress(progress),
	_meshBuilder(model, readOptions, _materialBuilder, _arrays, _skins) {
		_nodeTransforms.resize(model.nodes_count);

		_arrays = extractArrays(model);
		_skins = prepareSkins(model, _arrays);
	}

	osg::Node* build() {
		// glTF is Y-up; rotate to Z-up unless the caller passes "gltfZUp", which declares the asset
		// itself already Z-up (osgEarth's 3D Tiles reader passes it for tilesets with
		// asset.gltfUpAxis == "z").
		bool zUp =
			_readOptions &&
			_readOptions->getOptionString().find("gltfZUp") != std::string::npos
		;

		osg::MatrixTransform* root = new osg::MatrixTransform();

		if(!zUp) root->setMatrix(osg::Matrixd::rotate(
			osg::Vec3d(0, 1, 0),
			osg::Vec3d(0, 0, 1)
		));

		for(std::uint32_t sceneIndex = 0; sceneIndex < _model.scenes_count; sceneIndex++) {
			const tg3_scene& scene = _model.scenes[sceneIndex];

			for(std::uint32_t nodeSlot = 0; nodeSlot < scene.nodes_count; nodeSlot++) {
				if(osg::Node* node = _createNode(scene.nodes[nodeSlot])) root->addChild(node);
			}
		}

		attachExtras(root, _model.ext);

		_installAnimationCallback(root);

		if(_shouldAttachSkins()) attachSkins(_nodeTransforms, _skins);
		else GLTF_NOTIFY(1) << "skinning disabled by gltfSkipSkinning option" << std::endl;

		root->getOrCreateStateSet()->setAttributeAndModes(
			new osg::CullFace(osg::CullFace::BACK),
			osg::StateAttribute::ON
		);

		// A model with KHR_lights_punctual lights gets a LightSet on its root, so its LightSources
		// light it wherever it is loaded. The usual StateAttribute rules decide what wins: an
		// application's own LightSet attached with OVERRIDE above the model replaces this one, for
		// both the LightSources and the shading. A deferred pipeline needs gltfSkipLightSet (the
		// lighting pass cannot see a LightSet under the geometry camera).
		if(_lightCount) {
			if(_shouldAddLightSet()) {
				root->getOrCreateStateSet()->setAttributeAndModes(new osgx::LightSet());

				GLTF_NOTIFY(1) << "added a LightSet for " << _lightCount << " light(s)" << std::endl;
			}

			else GLTF_NOTIFY(1) << "LightSet disabled by gltfSkipLightSet option" << std::endl;
		}

		return root;
	}

private:
	const tg3_model& _model;
	const osgDB::Options* _readOptions;
	TextureLoader _textureLoader;
	MaterialBuilder _materialBuilder;
	Reader::ProgressCallback _progress;
	std::vector<osg::ref_ptr<osg::Array>> _arrays;
	std::vector<osg::ref_ptr<SkinData>> _skins;
	MeshBuilder _meshBuilder;
	std::vector<osg::observer_ptr<osg::MatrixTransform>> _nodeTransforms;
	std::uint64_t _nodesBuilt = 0;
	std::size_t _lightCount = 0;

	// `mirrored` says whether the parent's global transform (from the glTF scene root) has a
	// negative determinant.
	osg::Node* _createNode(int nodeIdx, unsigned depth = 0, bool mirrored = false) {
		if(nodeIdx < 0 || static_cast<std::uint32_t>(nodeIdx) >= _model.nodes_count) return nullptr;

		const std::uint32_t nodeIndex = static_cast<std::uint32_t>(nodeIdx);
		const tg3_node& node = _model.nodes[nodeIndex];
		std::string nodeName = tg3_to_string(node.name);

		GLTF_NOTIFY(depth)
			<< "createNode '" << nodeName << "'"
			<< " node=" << nodeIdx
			<< " mesh=" << node.mesh
			<< " skin=" << node.skin
			<< " children=" << node.children_count << std::endl
		;

		// One tick per node regardless of depth. model.nodes_count includes
		// unreferenced nodes, so it is an upper-bound denominator.
		_nodesBuilt++;

		if(_progress) _progress(Reader::Progress{
			Reader::Stage::BuildingNodes,
			_nodesBuilt,
			_model.nodes_count,
			{},
			Reader::computeOverall(Reader::Stage::BuildingNodes, _nodesBuilt, _model.nodes_count, {})
		});

		osg::MatrixTransform* transform = new osg::MatrixTransform();

		// v3 always populates translation/rotation/scale with spec defaults (and matrix with
		// an identity diagonal) regardless of whether the JSON specified them - has_matrix is
		// the real, explicit "was a matrix given" signal, replacing the old size()==16/3/3/4
		// presence-check idiom entirely.
		if(node.has_matrix) {
			transform->setMatrix(osg::Matrixd(node.matrix));
		}
		else {
			osg::Matrixd scale = osg::Matrixd::scale(node.scale[0], node.scale[1], node.scale[2]);
			osg::Matrixd rotation;

			rotation.makeRotate(osg::Quat(
				node.rotation[0],
				node.rotation[1],
				node.rotation[2],
				node.rotation[3]
			));

			osg::Matrixd translation = osg::Matrixd::translate(
				node.translation[0],
				node.translation[1],
				node.translation[2]
			);

			transform->setMatrix(scale * rotation * translation);
		}

		_nodeTransforms[nodeIndex] = transform;

		// glTF 2.0, "Instantiation": the determinant of a node's global transform decides the winding
		// of its triangles; positive means counter-clockwise, negative clockwise. A node whose own
		// matrix mirrors flips that for itself and everything below it, so it gets the FrontFace that
		// matches its new global sign (two mirrors cancel out). Mesh data stays shared between
		// mirrored and unmirrored instances. Checked once here, so animating a scale through zero
		// would not be followed.
		if(determinant3x3(transform->getMatrix()) < 0.0) {
			mirrored = !mirrored;

			transform->getOrCreateStateSet()->setAttribute(new osg::FrontFace(mirrored ?
				osg::FrontFace::CLOCKWISE :
				osg::FrontFace::COUNTER_CLOCKWISE
			));

			GLTF_NOTIFY(depth) << "node '" << nodeName << "' mirrors; "
				<< (mirrored ? "clockwise" : "counter-clockwise") << " faces are front" << std::endl;
		}

		attachExtras(transform, node.ext);

		if(node.skin >= 0) {
			const std::size_t skinIndex = static_cast<std::size_t>(node.skin);

			if(skinIndex < _skins.size() && _skins[skinIndex].valid()) {
				_skins[skinIndex]->skinnedNodes.push_back(transform);
			}
		}

		if(node.mesh >= 0) {
			const std::uint32_t meshIndex = static_cast<std::uint32_t>(node.mesh);

			if(meshIndex < _model.meshes_count) transform->addChild(_meshBuilder.makeMesh(
				_model.meshes[meshIndex],
				node.skin
			));
		}

		if(node.light >= 0) {
			if(osgx::LightSource* source = _createLight(node.light, depth)) {
				transform->addChild(source);

				_lightCount++;
			}
		}

		for(std::uint32_t childSlot = 0; childSlot < node.children_count; childSlot++) {
			if(osg::Node* child = _createNode(node.children[childSlot], depth + 1, mirrored)) {
				transform->addChild(child);
			}
		}

		transform->setName(nodeName);

		return transform;
	}

	// A KHR_lights_punctual light as an osgx::LightSource: it sits at its node's origin and shines
	// down the node's local -Z, as the extension defines. A light without a `range` keeps the
	// default inverse-square falloff; with one it uses Light::Falloff::Windowed (the extension's
	// recommended window). Intensity is used as is: osgx's point/spot radiance is
	// color * intensity / d^2 and its directional radiance color * intensity, which is how the
	// extension's candela/lux values read.
	osgx::LightSource* _createLight(int lightIdx, unsigned depth) const {
		if(static_cast<std::uint32_t>(lightIdx) >= _model.lights_count) {
			GLTF_NOTIFY(depth) << "invalid KHR_lights_punctual light " << lightIdx << std::endl;

			return nullptr;
		}

		const tg3_light& gltfLight = _model.lights[lightIdx];
		const std::string type = tg3_to_string(gltfLight.type);
		osgx::Light light;

		if(type == "directional") light.type = osgx::Light::Type::Directional;
		else if(type == "point") light.type = osgx::Light::Type::Point;
		else if(type == "spot") light.type = osgx::Light::Type::Spot;
		else {
			GLTF_NOTIFY(depth) << "unknown KHR_lights_punctual type '" << type << "'" << std::endl;

			return nullptr;
		}

		light.color = osg::Vec3d(gltfLight.color[0], gltfLight.color[1], gltfLight.color[2]);
		light.intensity = static_cast<float>(gltfLight.intensity);
		light.innerConeAngle = static_cast<float>(gltfLight.spot.inner_cone_angle);
		light.outerConeAngle = static_cast<float>(gltfLight.spot.outer_cone_angle);

		if(gltfLight.range > 0.0 && light.type != osgx::Light::Type::Directional) {
			light.falloff = osgx::Light::Falloff::Windowed;
			light.range = static_cast<float>(gltfLight.range);
		}

		auto* lightSource = new osgx::LightSource(light);

		lightSource->setName(tg3_to_string(gltfLight.name));

		attachExtras(lightSource, gltfLight.ext);

		GLTF_NOTIFY(depth)
			<< "light '" << lightSource->getName() << "' " << type
			<< " intensity=" << light.intensity
			<< " range=" << gltfLight.range << std::endl
		;

		return lightSource;
	}

	void _installAnimationCallback(osg::Node* root) const {
		const bool skipAnimation =
			_readOptions &&
			_readOptions->getOptionString().find("gltfSkipAnimation") != std::string::npos
		;

		installAnimationCallback(
			_model,
			_arrays,
			_nodeTransforms,
			root,
			skipAnimation
		);
	}

	bool _shouldAddLightSet() const {
		return !(
			_readOptions &&
			_readOptions->getOptionString().find("gltfSkipLightSet") != std::string::npos
		);
	}

	bool _shouldAttachSkins() const {
		return !(
			_readOptions &&
			_readOptions->getOptionString().find("gltfSkipSkinning") != std::string::npos
		);
	}
};

osg::Node* buildScene(
	const tg3_model& model,
	const std::string& referrer,
	const osgDB::Options* readOptions,
	TextureCache* textureCache,
	const Reader::ProgressCallback& progress
) {
	SceneBuilder builder(model, referrer, readOptions, textureCache, progress);

	return builder.build();
}

}
