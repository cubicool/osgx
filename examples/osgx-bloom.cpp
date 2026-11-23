// vimrun! ./examples/osgx-bloom
// vimrun! ./examples/osgx-bloom --env papermill
//
// osgx::Bloom on its own: a row of metallic polyhedra and three small emissive "lamps", rendered
// through the full post chain
//
//   PBRGBuffer -> PBRLightingPass (hdrOutput) -> Bloom -> TonemapPass -> window
//
// with every Bloom/TonemapPass value live in an ImGui panel. The lamps' emissive color is HDR
// (well above 1.0), the textbook bloom source; the metals add smaller glints from the environment
// and the point light. "View" shows the final image, the bloom texture alone, or the linear HDR
// input, so each stage can be inspected.
//
// Bloom and TonemapPass share one exposure uniform (TonemapPass::Options::exposureUniform), so
// raising exposure also lowers the luminance a pixel needs before it blooms.

#include "osgx-example.hpp"

#include "osgx/Bloom.hpp"
#include "osgx/Callbacks.hpp"
#include "osgx/Core.hpp"
#include "osgx/Library.hpp"
#include "osgx/Light.hpp"
#include "osgx/PBR.hpp"
#include "osgx/PBRDeferred.hpp"
#include "osgx/Shapes.hpp"
#include "osgx/TextureView.hpp"
#include "osgx/Tonemap.hpp"
#include "osgx/gltf/Environment.hpp"

#ifdef OSGX_IMGUI
#include "osgx/ImGui.hpp"
#endif

OSGX_DISABLE_WARNINGS

#include <osg/ArgumentParser>
#include <osg/Geode>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

OSGX_ENABLE_WARNINGS

#include <iterator>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr int WIDTH = 1280;
constexpr int HEIGHT = 800;

// The lamps' emissive color before the "Lamp Intensity" multiplier.
const osg::Vec3 LAMP_COLORS[] = {
	osg::Vec3(1.0f, 0.45f, 0.15f),
	osg::Vec3(0.2f, 0.55f, 1.0f),
	osg::Vec3(0.4f, 1.0f, 0.5f)
};

constexpr float LAMP_INTENSITY = 6.0f;

osgx::Material* addShape(
	osg::Geode* geode,
	osgx::Polyhedron* shape,
	const osg::Vec4& baseColor,
	float roughness,
	float metallic
) {
	auto* material = new osgx::Material();

	material->setBaseColor(baseColor);
	material->setRoughness(roughness);
	material->setMetallic(metallic);

	shape->getOrCreateStateSet()->setAttributeAndModes(material);
	geode->addDrawable(shape);

	return material;
}

}

int main(int argc, char** argv) {
	osg::ArgumentParser args(&argc, argv);

	auto options = example::readArguments(args);
	auto lib = osgx::initialize(args);

	args.getApplicationUsage()->setCommandLineUsage(
		std::string(args.getApplicationName()) + " [--env <name>]"
	);
	args.getApplicationUsage()->addCommandLineOption(
		"--env <name>",
		"Pre-baked environment manifest (osgx::gltf::findEnvironment()); default papermill."
	);

	std::string envName = "papermill";

	args.read("--env", envName);

	osgViewer::Viewer viewer(args);

	// Dear ImGui's single global context must only be touched from one thread.
	viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

	example::setUpWindow(viewer, options, 50, 50, WIDTH, HEIGHT);

	// --- Scene -------------------------------------------------------------------------------- //

	auto geode = osgx::make_ref<osg::Geode>();

	// Chrome, gold, copper, and a red dielectric for contrast.
	addShape(
		geode,
		new osgx::Icosahedron(osg::Vec3(-4.5f, 0.0f, 0.0f)),
		osg::Vec4(0.95f, 0.95f, 0.95f, 1.0f),
		0.1f,
		1.0f
	);
	addShape(
		geode,
		new osgx::Dodecahedron(osg::Vec3(-1.5f, 0.0f, 0.0f)),
		osg::Vec4(1.0f, 0.78f, 0.34f, 1.0f),
		0.25f,
		1.0f
	);
	addShape(
		geode,
		new osgx::Octahedron(osg::Vec3(1.5f, 0.0f, 0.0f)),
		osg::Vec4(0.95f, 0.64f, 0.54f, 1.0f),
		0.35f,
		1.0f
	);
	addShape(
		geode,
		new osgx::Cube(osg::Vec3(4.5f, 0.0f, 0.0f), 0.8f),
		osg::Vec4(0.6f, 0.08f, 0.06f, 1.0f),
		0.5f,
		0.0f
	);

	std::vector<osgx::Material*> lamps;

	for(std::size_t i = 0; i < std::size(LAMP_COLORS); i++) {
		const float x = -3.0f + 3.0f * static_cast<float>(i);
		auto* lamp = addShape(
			geode,
			new osgx::Tetrahedron(osg::Vec3(x, 0.0f, 1.6f), 0.3f),
			osg::Vec4(0.05f, 0.05f, 0.05f, 1.0f),
			0.8f,
			0.0f
		);

		lamp->setEmissiveFactor(LAMP_COLORS[i] * LAMP_INTENSITY);
		lamps.push_back(lamp);
	}

	const auto manifest = osgx::gltf::findEnvironment(envName);

	if(manifest.empty()) {
		std::cerr << "Failed to find environment manifest: " << envName << std::endl;

		return 1;
	}

	osg::ref_ptr<osgx::Environment> environment = osgx::gltf::loadEnvironment(manifest);

	if(!environment) {
		std::cerr << "Failed to load environment: " << manifest << std::endl;

		return 1;
	}

	// --- Post chain --------------------------------------------------------------------------- //

	auto gbuffer = osgx::PBRGBuffer::create(geode, WIDTH, HEIGHT);

	osgx::PBRLightingPass::Options lightingOptions;

	lightingOptions.environment = environment;
	// Linear HDR into lighting.hdrTexture instead of the window.
	lightingOptions.hdrOutput = true;

	auto lighting = osgx::PBRLightingPass::create(gbuffer, lightingOptions);

	if(!gbuffer.valid() || !lighting.valid()) {
		std::cerr << "Failed to build the deferred passes" << std::endl;

		return 1;
	}

	auto lights = osgx::make_ref<osgx::LightSet>();

	// A key light plus a point light close above the metals, for bright specular glints.
	lights->setDirectional(0, osg::Vec3(-0.4f, 0.5f, -0.75f), osg::Vec3(1.0f, 0.95f, 0.9f), 2.0f);
	lights->setPoint(1, osg::Vec3(0.0f, -2.5f, 2.5f), osg::Vec3(1.0f, 1.0f, 1.0f), 40.0f);
	lighting.node->getOrCreateStateSet()->setAttributeAndModes(lights);

	auto bloom = osgx::Bloom::create(lighting.hdrTexture);

	osgx::TonemapPass::Options tonemapOptions;

	// One exposure for both: the bloom threshold is measured against what the window shows.
	tonemapOptions.exposureUniform = bloom.exposure;
	tonemapOptions.layers = {{bloom.texture, 0.5f}};

	auto tonemap = osgx::TonemapPass::create(lighting.hdrTexture, tonemapOptions);

	if(!bloom.valid() || !tonemap.valid()) {
		std::cerr << "Failed to build the bloom/tonemap passes" << std::endl;

		return 1;
	}

	// "View": one intermediate texture over the window, drawn after the tonemap pass.
	auto textureView = osgx::make_ref<osgx::TextureView>();

	textureView->setRenderOrder(osg::Camera::POST_RENDER, osgx::TonemapPass::RENDER_ORDER + 1);

	// ImGui draws with the last camera, so nothing paints over it: an empty POST_RENDER camera
	// after the texture view.
	auto overlay = osgx::make_ref<osg::Camera>();

	overlay->setName("osgx-bloom.overlay");
	overlay->setRenderOrder(osg::Camera::POST_RENDER, osgx::TonemapPass::RENDER_ORDER + 2);
	overlay->setClearMask(0);
	overlay->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
	overlay->setAllowEventFocus(false);

	auto root = osgx::make_ref<osg::Group>();

	if(environment->getBakeRoot()) root->addChild(environment->getBakeRoot());

	root->addChild(gbuffer.gbuffer.camera);
	root->addChild(lighting.node);
	root->addChild(bloom.node);
	root->addChild(tonemap.node);
	root->addChild(textureView);
	root->addChild(overlay);

	viewer.setSceneData(root);
	viewer.setCameraManipulator(new osgGA::TrackballManipulator());
	viewer.addEventHandler(new osgViewer::StatsHandler());
	// Bloom adds light, which shows against a dark background.
	viewer.getCamera()->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));

	// Every pass follows the window.
	auto resizeHandler = osgx::make_ref<osgx::ResizeHandler>();

	resizeHandler->add(gbuffer);
	resizeHandler->add(lighting);
	resizeHandler->add(bloom);

	viewer.addEventHandler(resizeHandler.get());

	std::cout
		<< "osgx-bloom: PBRLightingPass (hdrOutput) -> Bloom (" << bloom.cameras.size()
		<< " passes) -> TonemapPass" << std::endl
	;

#ifdef OSGX_IMGUI
	auto* gui = new osgx::imgui::Widget(viewer, overlay);
	auto* strength = tonemap.strengths[0].get();
	auto* hdrTexture = lighting.hdrTexture.get();
	auto* bloomTexture = bloom.texture.get();
	auto* view = textureView.get();
	const auto passes = bloom.cameras.size();

	gui->addSection("Bloom", [
		strength, bloom, view, hdrTexture, bloomTexture, lamps, passes
	](osg::RenderInfo&) {
		static bool enabled = true;
		static float strength_ = 0.5f;
		static float exposure_ = 0.0f;
		static float threshold_ = 1.0f;
		static float knee_ = 0.5f;
		static float maxLuminance_ = 8.0f;
		static float scatter_ = 0.7f;
		static float lampIntensity_ = LAMP_INTENSITY;
		static int view_ = 0;

		if(ImGui::RadioButton("Final", &view_, 0)) view->hide();

		ImGui::SameLine();

		if(ImGui::RadioButton("Bloom Only", &view_, 1)) {
			view->show(bloomTexture, osgx::TextureView::Mode::SRGB);
		}

		ImGui::SameLine();

		if(ImGui::RadioButton("HDR Input", &view_, 2)) {
			view->show(hdrTexture, osgx::TextureView::Mode::SRGB);
		}

		if(ImGui::Checkbox("Enabled", &enabled)) strength->set(enabled ? strength_ : 0.0f);

		if(ImGui::SliderFloat("Strength", &strength_, 0.0f, 2.0f) && enabled) {
			strength->set(strength_);
		}

		if(ImGui::SliderFloat("Exposure (EV)", &exposure_, -4.0f, 4.0f)) {
			bloom.exposure->set(exposure_);
		}

		if(ImGui::SliderFloat("Threshold", &threshold_, 0.0f, 4.0f)) {
			bloom.threshold->set(threshold_);
		}

		if(ImGui::SliderFloat("Knee", &knee_, 0.0f, 2.0f)) bloom.knee->set(knee_);

		if(ImGui::SliderFloat("Max Luminance", &maxLuminance_, 1.0f, 32.0f)) {
			bloom.maxLuminance->set(maxLuminance_);
		}

		if(ImGui::SliderFloat("Scatter", &scatter_, 0.0f, 1.0f)) bloom.scatter->set(scatter_);

		if(ImGui::SliderFloat("Lamp Intensity", &lampIntensity_, 0.0f, 20.0f)) {
			for(std::size_t i = 0; i < lamps.size(); i++) {
				lamps[i]->setEmissiveFactor(LAMP_COLORS[i] * lampIntensity_);
			}
		}

		ImGui::Text("%zu passes (levels are fixed at create())", passes);
	}, osgx::imgui::SectionOptions::create(false, true));
#endif

	return example::run(viewer, options);
}
