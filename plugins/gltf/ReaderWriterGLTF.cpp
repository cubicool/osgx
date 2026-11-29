#include "osgx/gltf/Reader.hpp"

OSGX_DISABLE_WARNINGS

#include <osgDB/FileNameUtils>
#include <osgDB/Registry>

OSGX_ENABLE_WARNINGS

class ReaderWriterGLTF: public osgDB::ReaderWriter {
public:
	ReaderWriterGLTF() {
		supportsExtension("gltf", "glTF 2.0 ASCII");
		supportsExtension("glb", "glTF 2.0 binary");

		supportsOption(
			"gltfZUp",
			"The asset is already Z-up: skip the default glTF Y-up to OSG Z-up rotation (same "
			"meaning as osgEarth's glTF reader, which 3D Tiles uses for gltfUpAxis \"z\")"
		);
		supportsOption("gltfSkipNormals", "Do not generate normals for primitives that lack them");
		supportsOption(
			"gltfSkipSpecGlossBake",
			"Bind KHR_materials_pbrSpecularGlossiness textures as-is instead of baking them to "
			"metallic-roughness"
		);
		supportsOption("gltfSkipAnimation", "Do not load animations");
		supportsOption("gltfSkipSkinning", "Do not apply skins; meshes stay in their bind pose");
		supportsOption(
			"gltfSkipExtras",
			"Do not keep glTF extras/extensions as \"gltf.extras\"/\"gltf.extensions\" user values"
		);
		supportsOption(
			"gltfSkipLightSet",
			"Do not add a LightSet to models with KHR_lights_punctual lights (e.g. deferred rendering)"
		);
		supportsOption(
			"gltfStripPNGColorMetadata",
			"Ignore gAMA/cHRM/iCCP/sRGB chunks when decoding PNG textures"
		);
	}

	const char* className() const override { return "glTF 2.0 plugin"; }

	ReadResult readObject(
		const std::string& location,
		const osgDB::Options* options
	) const override {
		return readNode(location, options);
	}

	ReadResult readNode(
		const std::string& location,
		const osgDB::Options* options
	) const override {
		const std::string ext = osgDB::getLowerCaseFileExtension(location);

		if(!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

		osgx::gltf::Reader reader;

		reader.setTextureCache(&_cache);

		return reader.read(location, ext == "glb", options);
	}

private:
	mutable osgx::gltf::Reader::TextureCache _cache;
};

REGISTER_OSGPLUGIN(gltf, ReaderWriterGLTF)
