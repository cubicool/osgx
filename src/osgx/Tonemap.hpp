#pragma once

#include "Core.hpp"
#include "Shader.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Camera>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/ref_ptr>

OSGX_ENABLE_WARNINGS

#include <vector>

namespace osgx {

// ================================================================================================
// TonemapPass - turns a linear HDR texture (PBRLightingPass::hdrTexture, from
// PBRLightingPass::Options::hdrOutput) into display values in the window.
//
// A POST_RENDER, ABSOLUTE_RF fullscreen-quad camera, depth test off, at RENDER_ORDER (after the
// lighting pass at order 0 and any passes between them, such as bloom). Per pixel:
//
//   color = hdr.rgb + sum(layer.texture.rgb * layer.strength)
//   color *= exp2(exposure)
//   color = osgx_Tonemap(color)       (TONEMAP_HOOK_DEFAULT, or Hook::Tonemap's substitute)
//   color = pow(color, 1 / 2.2)
//
// the same curve and gamma the lighting pass applies when it draws to the window, so
// lighting(window) and lighting(hdrOutput) + TonemapPass match.
//
// hdr alpha 0 marks a pixel with no geometry (the lighting pass leaves hdrTexture's clear value
// there). The pass writes premultiplied alpha - (color, 1) for geometry, (color, 0) elsewhere -
// with blending ONE, ONE_MINUS_SRC_ALPHA: geometry replaces the window's contents, and on
// background pixels the window's clear color shows with the layers' tonemapped contribution
// (a bloom halo, for example) added on top.
// ================================================================================================
struct TonemapPass {
	// The POST_RENDER order create() assigns. Passes reading hdrTexture before tonemapping use
	// orders between the lighting pass (0) and this; overlays drawn after tonemapping use higher.
	static constexpr int RENDER_ORDER = 100;

	// The exposure uniform's name (float, EV stops). Bloom reads the same name, so one uniform
	// object can drive both: see Options::exposureUniform.
	static constexpr const char* EXPOSURE_UNIFORM = "osgx_exposure";

	// A texture added to the HDR color before exposure (bloom, lens dirt). Same size as the HDR
	// texture or not: it is sampled with the quad's own UVs, so any resolution works.
	struct Layer {
		osg::ref_ptr<osg::Texture2D> texture;
		float strength = 1.0f;
	};

	struct Options {
		// Exposure in EV stops: color is multiplied by exp2(exposure).
		float exposure = 0.0f;
		// An existing exposure uniform to use instead of creating one (`exposure` is then
		// ignored): normally Bloom::exposure, so the bloom threshold and the image share one
		// exposure. Must be a float named EXPOSURE_UNIFORM (create() throws
		// std::invalid_argument otherwise).
		osg::ref_ptr<osg::Uniform> exposureUniform;
		// Hook::Tonemap substitutes the osgx_Tonemap() definition (default TONEMAP_HOOK_DEFAULT).
		osgx::HookList hooks = {};
		std::vector<Layer> layers = {};
	};

	osg::ref_ptr<osg::Camera> node;
	// Live-tunable, read every draw: EXPOSURE_UNIFORM (float, EV); Options::exposureUniform if
	// given.
	osg::ref_ptr<osg::Uniform> exposure;
	// One per Options::layers entry, in order: "osgx_tonemapStrength<i>" (float).
	std::vector<osg::ref_ptr<osg::Uniform>> strengths;

	bool valid() const;

	// `hdr` is bound on unit 0, each layer on unit 1 + its index.
	static TonemapPass create(osg::Texture2D* hdr, const Options& options);
	static TonemapPass create(osg::Texture2D* hdr);
};

}
