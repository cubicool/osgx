#include "osgx-python.hpp"
#include "osgx/Tonemap.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Camera>
#include <osg/Texture2D>

OSGX_ENABLE_WARNINGS

namespace osgx_python {

void bind_tonemap(py::module_& m) {
	py::class_<osgx::TonemapPass> pass(
		m,
		"TonemapPass",
		"The result of TonemapPass.create(): a POST_RENDER fullscreen pass turning a linear HDR "
		"texture (PBRLightingPass.hdrTexture) into display values in the window - layers added, "
		"exposure, the osgx_Tonemap() curve, then the same gamma the lighting pass uses. hdr "
		"alpha 0 marks background: the window's clear color shows there, with the layers' "
		"tonemapped contribution added (premultiplied-alpha blending)."
	);

	py::class_<osgx::TonemapPass::Layer>(
		pass,
		"Layer",
		"A texture added to the HDR color before exposure (bloom, lens dirt), scaled by strength."
	)
		.def(
			py::init([](osg::Texture2D* texture, float strength) {
				return osgx::TonemapPass::Layer{texture, strength};
			}),
			"texture"_a,
			"strength"_a=1.0f
		)
		.def_readwrite("texture", &osgx::TonemapPass::Layer::texture)
		.def_readwrite("strength", &osgx::TonemapPass::Layer::strength)
	;

	py::class_<osgx::TonemapPass::Options>(pass, "Options", "TonemapPass.create() inputs.")
		.def(
			py::init([](
				float exposure,
				osg::Uniform* exposureUniform,
				py::object hooks,
				std::vector<osgx::TonemapPass::Layer> layers
			) {
				osgx::TonemapPass::Options options;

				options.exposure = exposure;
				options.exposureUniform = exposureUniform;
				options.hooks = pyx::unpack_one_or_many<osgx::HookList::value_type>(hooks);
				options.layers = std::move(layers);

				return options;
			}),
			"exposure"_a=0.0f,
			"exposureUniform"_a=nullptr,
			"hooks"_a=py::dict(),
			"layers"_a=std::vector<osgx::TonemapPass::Layer>(),
			"Constructs the options; every argument is optional."
		)
		.def_readwrite(
			"exposure", &osgx::TonemapPass::Options::exposure,
			"Initial exposure in EV stops (color *= 2**exposure); live through "
			"TonemapPass.exposure."
		)
		.def_readwrite(
			"exposureUniform", &osgx::TonemapPass::Options::exposureUniform,
			"An existing exposure uniform to use instead of creating one (exposure is then "
			"ignored) - normally osgx.Bloom.exposure, so the bloom threshold and the image share "
			"one exposure. Must be a float named TonemapPass.EXPOSURE_UNIFORM (create() raises "
			"ValueError otherwise)."
		)
		.def_property(
			"hooks",
			[](const osgx::TonemapPass::Options& self) { return self.hooks; },
			[](osgx::TonemapPass::Options& self, py::object hooks) {
				self.hooks = pyx::unpack_one_or_many<osgx::HookList::value_type>(hooks);
			},
			"osgx.Hook.Tonemap substitutes the osgx_Tonemap() definition (same accepted shapes as "
			"PBRLightingPass.Options.hooks)."
		)
		.def_readwrite(
			"layers", &osgx::TonemapPass::Options::layers,
			"TonemapPass.Layer entries added to the HDR color before exposure."
		)
	;

	pass
		.def(py::init<>(), "Constructs an empty, invalid TonemapPass.")
		.def_readonly_static(
			"RENDER_ORDER",
			&osgx::TonemapPass::RENDER_ORDER,
			"The POST_RENDER order create() assigns: after the lighting pass (0) and passes "
			"between them (bloom); overlays drawn after tonemapping use higher orders."
		)
		.def_property_readonly_static(
			"EXPOSURE_UNIFORM",
			[](py::object) { return std::string(osgx::TonemapPass::EXPOSURE_UNIFORM); },
			"The exposure uniform's name (float, EV); osgx.Bloom reads the same name."
		)
		.def_readwrite("node", &osgx::TonemapPass::node, "The fullscreen-quad camera.")
		.def_readwrite(
			"exposure", &osgx::TonemapPass::exposure,
			"The exposure uniform (float, EV; Options.exposureUniform if given); set its value at "
			"any time."
		)
		.def_readwrite(
			"strengths", &osgx::TonemapPass::strengths,
			"One strength uniform (float) per Options.layers entry, in order."
		)
		.def("valid", &osgx::TonemapPass::valid, "True once node is set.")
		.def_static(
			"create",
			static_cast<osgx::TonemapPass (*) (osg::Texture2D*, const osgx::TonemapPass::Options&)>(
				&osgx::TonemapPass::create
			),
			"hdr"_a,
			"options"_a=osgx::TonemapPass::Options{},
			"Builds the pass reading `hdr` (PBRLightingPass.hdrTexture). Add node to the scene "
			"graph beside the lighting pass."
		)
	;
}

}
