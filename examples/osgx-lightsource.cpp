// vimrun! ./examples/osgx-lightsource
//
// osgx::LightSource: lights as scene-graph nodes. The scene's one osgx::LightSet sits on the root
// node's StateSet; every LightSource below it finds that LightSet through ordinary StateSet
// inheritance, acquires a free light index from it, and writes its own world position and
// direction into that index every update traversal. Nothing here ever tells a LightSource which
// LightSet or index to use.
//
// The graph:
//
//   root                       <- LightSet (StateSet), plus a hand-configured key light (index 0)
//    +- scene                  <- the shaded floor and cube
//    +- turntable (spinning)
//    |   +- arm 0 (offset, aimed at the cube) -> LightSource: red spot    (acquires index 1)
//    |   +- arm 1 (offset, aimed at the cube) -> LightSource: blue spot   (acquires index 2)
//    +- bobber (moving up and down)         -> LightSource: green point  (acquires index 3)
//    +- gizmos                 <- osgx::LightGizmos, drawn from the LightSet's live contents
//
// The spots ride the turntable and the point light rides the bobber purely because they are
// children of those MatrixTransforms - the same way a glTF model's KHR_lights_punctual lights
// (which the osgx glTF loader turns into LightSources) follow their nodes and animated joints. The
// key light shows that LightSources share a LightSet with lights configured by hand: index 0 was
// claimed by setDirectional(), so the LightSources skip it.
//
// For what each light type and LightSet parameter does (including sphere lights' sourceRadius),
// tuned live, see osgx-lights.cpp.

#include "osgx-example.hpp"

#include "osgx/osgx.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Geode>
#include <osg/GL>
#include <osg/Group>
#include <osg/Math>
#include <osg/MatrixTransform>
#include <osg/NodeCallback>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>
#include <osg/Uniform>

#include <osgGA/TrackballManipulator>

#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

OSGX_ENABLE_WARNINGS

#include <cmath>

namespace {

constexpr std::string_view VERTEX_SHADER = R"GLSL(
#version 460 core

in vec3 position;
in vec3 normal;

uniform mat4 osg_ModelViewProjectionMatrix;
uniform mat4 osg_ModelViewMatrix;
uniform mat3 osg_NormalMatrix;

out vec3 vNormal;
out vec3 vPosition;

void main() {
	vNormal = osg_NormalMatrix * normal;
	vPosition = (osg_ModelViewMatrix * vec4(position, 1.0)).xyz;
	gl_Position = osg_ModelViewProjectionMatrix * vec4(position, 1.0);
}
)GLSL";

// A minimal PBR surface lit by the LightSet's direct lights (osgx_DirectLighting()) plus a flat
// ambient term; the same composition osgx-lights.cpp uses.
constexpr std::string_view FRAGMENT_SHADER = R"GLSL(
#version 460 core

const float PI = 3.14159265359;

#pragma osgx::pbr MATERIAL_STRUCT
#pragma osgx::light DIRECT_LIGHTING_DECL

in vec3 vNormal;
in vec3 vPosition;

uniform mat4 osg_ViewMatrix;
uniform mat4 osg_ViewMatrixInverse;

uniform vec3 albedo;

out vec4 fragColor;

void main() {
	osgx_Material mat;

	mat.albedo = albedo;
	mat.ao = 1.0;
	mat.roughness = 0.45;
	mat.metallic = 0.0;
	mat.F0 = vec3(0.04);

	mat3 invViewRot = transpose(mat3(osg_ViewMatrix));
	vec3 N = invViewRot * normalize(vNormal);
	vec3 V = invViewRot * normalize(-vPosition);
	vec3 worldPos = (osg_ViewMatrixInverse * vec4(vPosition, 1.0)).xyz;

	vec3 color = 0.03 * mat.albedo + osgx_DirectLighting(N, V, worldPos, mat);

	fragColor = vec4(pow(clamp(color, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2)), 1.0);
}
)GLSL";

osg::ref_ptr<osg::Program> makeProgram() {
	auto program = osgx::make_nref<osg::Program>("osgx_lightsource_demo");

	program->addShader(new osg::Shader(osg::Shader::VERTEX, std::string(VERTEX_SHADER)));
	program->addShader(new osg::Shader(
		osg::Shader::FRAGMENT,
		osgx::resolveShaderLibs(std::string(FRAGMENT_SHADER))
	));
	program->addShader(new osg::Shader(
		osg::Shader::FRAGMENT,
		osgx::resolveShaderLibs(std::string(osgx::DIRECT_LIGHTING_HOOK_DEFAULT))
	));
	program->addShader(osgx::cachedShader(
		osg::Shader::FRAGMENT,
		osgx::resolveShaderLibs(std::string(osgx::SHADOW_FACTOR_HOOK_NONE))
	));
	program->addBindAttribLocation("position", 0);
	program->addBindAttribLocation("normal", 1);

	return program;
}

// Spins its MatrixTransform about +Z.
struct Spin: public osg::NodeCallback {
	double speed = 0.6; // radians per second

	void operator()(osg::Node* node, osg::NodeVisitor* nv) override {
		const double t = nv->getFrameStamp() ? nv->getFrameStamp()->getSimulationTime() : 0.0;

		auto* transform = static_cast<osg::MatrixTransform*>(node);

		transform->setMatrix(osg::Matrixd::rotate(t * speed, osg::Vec3d(0.0, 0.0, 1.0)));

		traverse(node, nv);
	}
};

// Moves its MatrixTransform up and down around `center`.
struct Bob: public osg::NodeCallback {
	osg::Vec3d center{0.0, -2.2, 1.6};
	double amplitude = 1.0;
	double speed = 1.3; // radians per second

	void operator()(osg::Node* node, osg::NodeVisitor* nv) override {
		const double t = nv->getFrameStamp() ? nv->getFrameStamp()->getSimulationTime() : 0.0;
		const osg::Vec3d offset(0.0, 0.0, std::sin(t * speed) * amplitude);

		auto* transform = static_cast<osg::MatrixTransform*>(node);

		transform->setMatrix(osg::Matrixd::translate(center + offset));

		traverse(node, nv);
	}
};

osg::ref_ptr<osg::Geode> makeBox(
	const osg::Vec3& center,
	const osg::Vec3& size,
	const osg::Vec3& albedo
) {
	auto geode = osgx::make_ref<osg::Geode>();

	geode->addDrawable(new osgx::Cube(center, size));
	geode->getOrCreateStateSet()->addUniform(new osg::Uniform("albedo", albedo));

	return geode;
}

// A spot LightSource on an arm `radius` out along +X and `height` up, aimed at `target`. The arm's
// matrix turns the LightSource's local -Z (the direction every LightSource shines) toward the target.
osg::ref_ptr<osg::MatrixTransform> makeSpotArm(
	double radius,
	double height,
	double angle,
	const osg::Vec3d& target,
	const osg::Vec3& color
) {
	const osg::Vec3d position(radius * std::cos(angle), radius * std::sin(angle), height);
	osg::Vec3d aim = target - position;

	aim.normalize();

	auto arm = osgx::make_ref<osg::MatrixTransform>(
		osg::Matrixd::rotate(osg::Vec3d(0.0, 0.0, -1.0), aim) * osg::Matrixd::translate(position)
	);

	arm->addChild(new osgx::LightSource({
		.type = osgx::Light::Type::Spot,
		.color = color,
		.intensity = 40.0f,
		.innerConeAngle = osg::DegreesToRadians(12.0f),
		.outerConeAngle = osg::DegreesToRadians(24.0f)
	}));

	return arm;
}

}

int main(int argc, char** argv) {
	osg::ArgumentParser args(&argc, argv);

	const auto options = example::readArguments(args);

	auto lib = osgx::initialize();

	auto root = osgx::make_ref<osg::Group>();
	auto* rootSS = root->getOrCreateStateSet();

	// The one LightSet: on the root, so the shaded scene AND every LightSource below inherit it.
	auto lights = osgx::make_ref<osgx::LightSet>();

	rootSS->setAttributeAndModes(lights);

	// A dim hand-configured key light. setDirectional() claims index 0, so the LightSources below
	// acquire 1, 2 and 3.
	lights->setDirectional(0, osg::Vec3(-0.3f, 0.4f, -1.0f), osg::Vec3(1.0f, 1.0f, 1.0f), 0.4f);

	auto scene = osgx::make_ref<osg::Group>();
	auto* sceneSS = scene->getOrCreateStateSet();

	sceneSS->setAttributeAndModes(makeProgram(), osg::StateAttribute::ON);
	sceneSS->setMode(GL_CULL_FACE, osg::StateAttribute::ON);

	const osg::Vec3 floorCenter(0.0f, 0.0f, -0.05f);
	const osg::Vec3 floorSize(8.0f, 8.0f, 0.1f);
	const osg::Vec3 floorColor(0.6f, 0.6f, 0.6f);
	const osg::Vec3 cubeColor(0.8f, 0.8f, 0.8f);

	scene->addChild(makeBox(floorCenter, floorSize, floorColor));
	scene->addChild(makeBox(osg::Vec3(0.0f, 0.0f, 0.6f), osg::Vec3(1.2f, 1.2f, 1.2f), cubeColor));

	const osg::Vec3d target(0.0, 0.0, 0.6);

	auto turntable = osgx::make_ref<osg::MatrixTransform>();

	turntable->setUpdateCallback(new Spin());
	turntable->addChild(makeSpotArm(2.6, 2.4, 0.0, target, osg::Vec3(1.0f, 0.25f, 0.2f)));
	turntable->addChild(makeSpotArm(2.6, 2.4, osg::PI, target, osg::Vec3(0.2f, 0.4f, 1.0f)));

	auto bobber = osgx::make_ref<osg::MatrixTransform>();

	bobber->setUpdateCallback(new Bob());
	bobber->addChild(new osgx::LightSource({
		.color = osg::Vec3(0.2f, 1.0f, 0.3f),
		.intensity = 6.0f
	}));

	// Gizmos read the LightSet itself, so they show exactly what the LightSources wrote.
	auto gizmos = osgx::make_ref<osgx::LightGizmos>(*lights, scene.get(), 0.12f, 2.0f);

	root->addChild(scene);
	root->addChild(turntable);
	root->addChild(bobber);
	root->addChild(gizmos);

	auto viewer = osgViewer::Viewer();

	viewer.setSceneData(root);

	auto* manip = new osgGA::TrackballManipulator();

	viewer.setCameraManipulator(manip);
	manip->setHomePosition(
		osg::Vec3d(6.0, -7.5, 5.5),
		osg::Vec3d(0.0, 0.0, 0.4),
		osg::Vec3d(0.0, 0.0, 1.0)
	);
	manip->home(0.0);
	viewer.getCamera()->setClearColor(osg::Vec4(0.03f, 0.035f, 0.06f, 1.0f));
	viewer.addEventHandler(new osgViewer::StatsHandler());

	return example::run(viewer, options);
}
