#pragma once

#include "Core.hpp"
#include "RTT.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Group>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/ref_ptr>

OSGX_ENABLE_WARNINGS

#include <vector>

namespace osgx {

// ================================================================================================
// Bloom - the glow around bright HDR highlights, from a linear HDR texture
// (PBRLightingPass::hdrTexture). The result is a texture to composite, normally as a
// TonemapPass::Layer: the strength lives there, not here.
//
// A chain of fullscreen RTT passes (Jimenez, "Next Generation Post Processing in Call of Duty:
// Advanced Warfare", SIGGRAPH 2014):
//
// 1. Prefilter, at half resolution: a 13-tap downsample of `hdr` with Karis averaging (each 2x2
//    group weighted by 1 / (1 + luma), so single very bright pixels cannot flicker), then a
//    soft-knee bright pass on the EXPOSED color (hdr * exp2(exposure), what TonemapPass will
//    show): luminance is clamped to `maxLuminance` (hue preserved), and the color scaled by
//    smoothstep(threshold, threshold + knee, luminance). The output is divided by exp2(exposure)
//    again, so TonemapPass's exposure applies to the image and its bloom alike.
// 2. Downsample: `levels - 1` further 13-tap downsamples, each half the size of the last.
// 3. Upsample: from the smallest level back up, each level becomes
//    mix(down[i], tent(up[i + 1]), scatter) - a 9-tap tent filter of the coarser level.
//
// `texture` (half resolution) is up[0]: a weighted blend of every level, wide and smooth. Its
// brightness matches the bright pass's, so a TonemapPass layer strength of 1 adds the full
// above-threshold energy back.
//
// Exposure: `exposure` is a uniform named TonemapPass::EXPOSURE_UNIFORM. Pass it as
// TonemapPass::Options::exposureUniform so one value drives both; otherwise the threshold is
// measured at Options::exposure while the image shows TonemapPass's own.
//
// Every pass is POST_RENDER (the lighting pass that writes `hdr` is), at orders renderOrder,
// renderOrder + 1, ... - all between the lighting pass (0) and TonemapPass::RENDER_ORDER.
// ================================================================================================
struct Bloom {
	struct Options {
		// Exposed luminance where the bright pass starts (1 = display white before tone mapping).
		float threshold = 1.0f;
		// Width of the soft transition above threshold (0 = a hard cut).
		float knee = 0.5f;
		// Luminance cap on what feeds the blur (the HDR image itself is untouched).
		float maxLuminance = 8.0f;
		// Mip levels, including the half-resolution prefilter; clamped so the smallest is at least
		// 2 pixels on its short side.
		int levels = 5;
		// 0 = the tightest glow (half resolution only), 1 = only the widest level.
		float scatter = 0.7f;
		// Initial exposure in EV stops (see the class comment).
		float exposure = 0.0f;
		// The first pass's POST_RENDER order; the chain uses 2 * levels - 1 consecutive orders.
		int renderOrder = 10;
	};

	osg::ref_ptr<osg::Group> node;
	// The bloom: half the HDR texture's resolution, linear HDR (RGB16F).
	osg::ref_ptr<osg::Texture2D> texture;
	// Live-tunable, read every draw.
	osg::ref_ptr<osg::Uniform> threshold;
	osg::ref_ptr<osg::Uniform> knee;
	osg::ref_ptr<osg::Uniform> maxLuminance;
	osg::ref_ptr<osg::Uniform> scatter;
	// TonemapPass::EXPOSURE_UNIFORM (float, EV); share it with the TonemapPass.
	osg::ref_ptr<osg::Uniform> exposure;
	// Prefilter, downsamples, then upsamples, in render order.
	std::vector<osg::ref_ptr<osgx::RTT>> cameras;

	bool valid() const;

	// Resizes every pass for an HDR texture of `width` x `height` (resize that texture's pass too).
	void resize(int width, int height);

	static Bloom create(osg::Texture2D* hdr, const Options& options);
	static Bloom create(osg::Texture2D* hdr);
};

}
