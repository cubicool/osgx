#include "osgx-python.hpp"
#include "osgx/Bloom.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Group>
#include <osg/Texture2D>

OSGX_ENABLE_WARNINGS

namespace osgx_python {

void bind_bloom(py::module_& m) {
	py::class_<osgx::Bloom> bloom(
		m,
		"Bloom",
		"The result of Bloom.create(): the glow around bright highlights of a linear HDR texture "
		"(PBRLightingPass.hdrTexture). A soft-knee bright pass at half resolution, then a "
		"downsample/upsample chain (Jimenez 13-tap down with Karis averaging on the first level, "
		"9-tap tent up). Composite `texture` as an osgx.TonemapPass.Layer; the strength lives "
		"there. Every pass is POST_RENDER, between the lighting pass and the TonemapPass."
	);

	py::class_<osgx::Bloom::Options>(bloom, "Options", "Bloom.create() inputs.")
		.def(
			py::init([](
				float threshold,
				float knee,
				float maxLuminance,
				int levels,
				float scatter,
				float exposure,
				int renderOrder
			) {
				osgx::Bloom::Options options;

				options.threshold = threshold;
				options.knee = knee;
				options.maxLuminance = maxLuminance;
				options.levels = levels;
				options.scatter = scatter;
				options.exposure = exposure;
				options.renderOrder = renderOrder;

				return options;
			}),
			"threshold"_a=1.0f,
			"knee"_a=0.5f,
			"maxLuminance"_a=8.0f,
			"levels"_a=5,
			"scatter"_a=0.7f,
			"exposure"_a=0.0f,
			"renderOrder"_a=10,
			"Constructs the options; every argument is optional."
		)
		.def_readwrite(
			"threshold", &osgx::Bloom::Options::threshold,
			"Exposed luminance where the bright pass starts (1 = display white before tone "
			"mapping)."
		)
		.def_readwrite(
			"knee", &osgx::Bloom::Options::knee,
			"Width of the soft transition above threshold (0 = a hard cut)."
		)
		.def_readwrite(
			"maxLuminance", &osgx::Bloom::Options::maxLuminance,
			"Luminance cap on what feeds the blur (the HDR image itself is untouched)."
		)
		.def_readwrite(
			"levels", &osgx::Bloom::Options::levels,
			"Mip levels including the half-resolution prefilter; clamped so the smallest is at "
			"least 2 pixels on its short side."
		)
		.def_readwrite(
			"scatter", &osgx::Bloom::Options::scatter,
			"0 = the tightest glow (half resolution only), 1 = only the widest level."
		)
		.def_readwrite(
			"exposure", &osgx::Bloom::Options::exposure,
			"Initial exposure in EV stops; the threshold applies to hdr * 2**exposure."
		)
		.def_readwrite(
			"renderOrder", &osgx::Bloom::Options::renderOrder,
			"The first pass's POST_RENDER order; the chain uses 2 * levels - 1 consecutive orders."
		)
	;

	bloom
		.def(py::init<>(), "Constructs an empty, invalid Bloom.")
		.def_readwrite("node", &osgx::Bloom::node, "The group of pass cameras.")
		.def_readwrite(
			"texture", &osgx::Bloom::texture,
			"The bloom: half the HDR texture's resolution, linear HDR (RGB16F)."
		)
		.def_readwrite("threshold", &osgx::Bloom::threshold, "Live threshold uniform (float).")
		.def_readwrite("knee", &osgx::Bloom::knee, "Live knee uniform (float).")
		.def_readwrite(
			"maxLuminance", &osgx::Bloom::maxLuminance, "Live maxLuminance uniform (float)."
		)
		.def_readwrite("scatter", &osgx::Bloom::scatter, "Live scatter uniform (float).")
		.def_readwrite(
			"exposure", &osgx::Bloom::exposure,
			"Live exposure uniform (float, EV, named osgx.TonemapPass.EXPOSURE_UNIFORM). Pass "
			"it as osgx.TonemapPass.Options(exposureUniform=...) so one value drives the bloom "
			"threshold and the image."
		)
		.def_readwrite(
			"cameras", &osgx::Bloom::cameras,
			"The pass cameras (osgx.RTT): prefilter, downsamples, then upsamples, in render order."
		)
		.def("valid", &osgx::Bloom::valid, "True once node and texture are set.")
		.def(
			"resize", &osgx::Bloom::resize, "width"_a, "height"_a,
			"Resizes every pass for an HDR texture of width x height (resize that texture's pass "
			"too)."
		)
		.def_static(
			"create",
			static_cast<osgx::Bloom (*) (osg::Texture2D*, const osgx::Bloom::Options&)>(
				&osgx::Bloom::create
			),
			"hdr"_a,
			"options"_a=osgx::Bloom::Options{},
			"Builds the chain reading `hdr`. Add node to the scene graph beside the lighting pass."
		)
	;
}

}
