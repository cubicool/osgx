#include "osgx/Bloom.hpp"
#include "osgx/Tonemap.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/GL>
#include <osg/Image>
#include <osg/StateSet>

OSGX_ENABLE_WARNINGS

#include <algorithm>
#include <string>

namespace osgx {

namespace {

// Jimenez's 13 taps around the output texel's center, in source texels:
//   a . b . c
//   . j . k .
//   d . e . f
//   . l . m .
//   g . h . i
// They form five overlapping 2x2 boxes: the center one (j k l m, weight 0.5) and four corner ones
// (weight 0.125 each).
constexpr const char DOWNSAMPLE_COMMON[] = R"GLSL(
#version 460 core

uniform sampler2D osgx_bloomSource;

in vec2 vUV;

out vec4 fragColor;

float luma(vec3 c) {
	return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 tap(vec2 offset) {
	vec2 texel = 1.0 / vec2(textureSize(osgx_bloomSource, 0));

	// max(): no negative or NaN input survives into the blur.
	return max(texture(osgx_bloomSource, vUV + offset * texel).rgb, vec3(0.0));
}

vec3 downsample(bool karis) {
	vec3 a = tap(vec2(-2.0, 2.0));
	vec3 b = tap(vec2(0.0, 2.0));
	vec3 c = tap(vec2(2.0, 2.0));
	vec3 d = tap(vec2(-2.0, 0.0));
	vec3 e = tap(vec2(0.0, 0.0));
	vec3 f = tap(vec2(2.0, 0.0));
	vec3 g = tap(vec2(-2.0, -2.0));
	vec3 h = tap(vec2(0.0, -2.0));
	vec3 i = tap(vec2(2.0, -2.0));
	vec3 j = tap(vec2(-1.0, 1.0));
	vec3 k = tap(vec2(1.0, 1.0));
	vec3 l = tap(vec2(-1.0, -1.0));
	vec3 m = tap(vec2(1.0, -1.0));

	vec3 boxes[5] = vec3[5](
		(j + k + l + m) * 0.25,
		(a + b + d + e) * 0.25,
		(b + c + e + f) * 0.25,
		(d + e + g + h) * 0.25,
		(e + f + h + i) * 0.25
	);

	float weights[5] = float[5](0.5, 0.125, 0.125, 0.125, 0.125);
	vec3 sum = vec3(0.0);
	float total = 0.0;

	for(int n = 0; n < 5; n++) {
		float w = weights[n];

		if(karis) w /= 1.0 + luma(boxes[n]);

		sum += boxes[n] * w;
		total += w;
	}

	return sum / total;
}
)GLSL";

constexpr const char PREFILTER_MAIN[] = R"GLSL(
uniform float osgx_bloomThreshold;
uniform float osgx_bloomKnee;
uniform float osgx_bloomMaxLuminance;
uniform float osgx_exposure;

void main() {
	float scale = exp2(osgx_exposure);
	vec3 c = downsample(true) * scale;
	float lum = luma(c);

	if(lum > osgx_bloomMaxLuminance) {
		c *= osgx_bloomMaxLuminance / lum;
		lum = osgx_bloomMaxLuminance;
	}

	float bright = osgx_bloomKnee > 0.0
		? smoothstep(osgx_bloomThreshold, osgx_bloomThreshold + osgx_bloomKnee, lum)
		: step(osgx_bloomThreshold, lum)
	;

	fragColor = vec4(c * bright / scale, 1.0);
}
)GLSL";

constexpr const char DOWNSAMPLE_MAIN[] = R"GLSL(
void main() {
	fragColor = vec4(downsample(false), 1.0);
}
)GLSL";

// A 3x3 tent (1 2 1 / 2 4 2 / 1 2 1) of the coarser level, one of its texels apart, blended with
// this level's own downsample.
constexpr const char UPSAMPLE_FRAG[] = R"GLSL(
#version 460 core

uniform sampler2D osgx_bloomCoarse;
uniform sampler2D osgx_bloomFine;
uniform float osgx_bloomScatter;

in vec2 vUV;

out vec4 fragColor;

vec3 tap(vec2 offset) {
	vec2 texel = 1.0 / vec2(textureSize(osgx_bloomCoarse, 0));

	return texture(osgx_bloomCoarse, vUV + offset * texel).rgb;
}

void main() {
	vec3 tent = tap(vec2(0.0, 0.0)) * 4.0;

	tent += tap(vec2(-1.0, 0.0)) * 2.0;
	tent += tap(vec2(1.0, 0.0)) * 2.0;
	tent += tap(vec2(0.0, -1.0)) * 2.0;
	tent += tap(vec2(0.0, 1.0)) * 2.0;
	tent += tap(vec2(-1.0, -1.0));
	tent += tap(vec2(1.0, -1.0));
	tent += tap(vec2(-1.0, 1.0));
	tent += tap(vec2(1.0, 1.0));
	tent /= 16.0;

	vec3 fine = texture(osgx_bloomFine, vUV).rgb;

	fragColor = vec4(mix(fine, tent, osgx_bloomScatter), 1.0);
}
)GLSL";

// Level `level`'s size for an HDR input of `size` pixels: level 0 is half resolution.
int levelSize(int size, int level) {
	return std::max(1, size >> (level + 1));
}

osg::ref_ptr<osg::Texture2D> makeTexture(int width, int height) {
	auto texture = osgx::make_ref<osg::Texture2D>();

	texture->setTextureSize(width, height);
	texture->setInternalFormat(GL_RGB16F);
	texture->setSourceFormat(GL_RGB);
	texture->setSourceType(GL_FLOAT);
	// LINEAR: every tap above relies on bilinear filtering between texels.
	texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
	texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
	texture->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
	texture->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);

	return texture;
}

osg::ref_ptr<osgx::RTT> makePass(
	const std::string& fragment,
	const char* name,
	osg::Texture2D* output,
	int order
) {
	auto rtt = osgx::RTT::fullscreenQuad(
		output->getTextureWidth(), output->getTextureHeight(), fragment.c_str()
	);

	rtt->setName(name);
	rtt->setRenderOrder(osg::Camera::POST_RENDER, order);
	// Every pass writes every pixel, unblended.
	rtt->setClearMask(0);
	rtt->attach(osg::Camera::COLOR_BUFFER0, output);

	return rtt;
}

void bindInput(osg::StateSet* ss, unsigned int unit, osg::Texture2D* texture, const char* sampler) {
	ss->setTextureAttributeAndModes(unit, texture, osg::StateAttribute::ON);
	ss->addUniform(new osg::Uniform(sampler, static_cast<int>(unit)));
}

// The level each camera renders: the prefilter and downsamples are levels 0..levels-1, the
// upsamples levels-2..0.
int cameraLevel(std::size_t index, std::size_t levels) {
	if(index < levels) return static_cast<int>(index);

	return static_cast<int>(levels - 2 - (index - levels));
}

}

bool Bloom::valid() const {
	return node.valid() && texture.valid();
}

void Bloom::resize(int width, int height) {
	const std::size_t levels = (cameras.size() + 1) / 2;

	for(std::size_t i = 0; i < cameras.size(); i++) {
		const int level = cameraLevel(i, levels);

		cameras[i]->resize(levelSize(width, level), levelSize(height, level));
	}
}

Bloom Bloom::create(osg::Texture2D* hdr, const Options& options) {
	Bloom result;

	if(!hdr) return result;

	// A texture built from an osg::Image has no texture size until it is first applied.
	const osg::Image* image = hdr->getImage();
	const int width = hdr->getTextureWidth() ? hdr->getTextureWidth() : (image ? image->s() : 0);
	const int height = hdr->getTextureHeight() ? hdr->getTextureHeight() : (image ? image->t() : 0);

	if(width <= 0 || height <= 0) return result;

	// The smallest level keeps at least 2 pixels on its short side.
	int levels = std::max(1, options.levels);

	while(levels > 1 && levelSize(std::min(width, height), levels - 1) < 2) levels--;

	result.threshold = new osg::Uniform("osgx_bloomThreshold", options.threshold);
	result.knee = new osg::Uniform("osgx_bloomKnee", options.knee);
	result.maxLuminance = new osg::Uniform("osgx_bloomMaxLuminance", options.maxLuminance);
	result.scatter = new osg::Uniform("osgx_bloomScatter", options.scatter);
	result.exposure = new osg::Uniform(osgx::TonemapPass::EXPOSURE_UNIFORM, options.exposure);
	result.node = osgx::make_ref<osg::Group>();
	result.node->setName("osgx_Bloom");

	std::vector<osg::ref_ptr<osg::Texture2D>> down;

	for(int level = 0; level < levels; level++) {
		down.push_back(makeTexture(levelSize(width, level), levelSize(height, level)));
	}

	const auto downAt = [&](int level) { return down[static_cast<std::size_t>(level)].get(); };

	int order = options.renderOrder;

	const auto add = [&](osgx::RTT* pass) {
		result.cameras.push_back(pass);
		result.node->addChild(pass);
	};

	// Prefilter: hdr -> down[0].
	auto prefilter = makePass(
		std::string(DOWNSAMPLE_COMMON) + PREFILTER_MAIN, "osgx_BloomPrefilter", downAt(0), order++
	);
	auto* ss = prefilter->getOrCreateStateSet();

	bindInput(ss, 0, hdr, "osgx_bloomSource");
	ss->addUniform(result.threshold);
	ss->addUniform(result.knee);
	ss->addUniform(result.maxLuminance);
	ss->addUniform(result.exposure);
	add(prefilter);

	// Downsamples: down[level - 1] -> down[level].
	for(int level = 1; level < levels; level++) {
		auto pass = makePass(
			std::string(DOWNSAMPLE_COMMON) + DOWNSAMPLE_MAIN,
			"osgx_BloomDownsample",
			downAt(level),
			order++
		);

		bindInput(pass->getOrCreateStateSet(), 0, downAt(level - 1), "osgx_bloomSource");
		add(pass);
	}

	// Upsamples: mix(down[level], tent(coarser)) -> up, from the second-smallest level to 0.
	osg::ref_ptr<osg::Texture2D> coarser = downAt(levels - 1);

	for(int level = levels - 2; level >= 0; level--) {
		auto up = makeTexture(levelSize(width, level), levelSize(height, level));
		auto pass = makePass(UPSAMPLE_FRAG, "osgx_BloomUpsample", up, order++);
		auto* upSS = pass->getOrCreateStateSet();

		bindInput(upSS, 0, coarser, "osgx_bloomCoarse");
		bindInput(upSS, 1, downAt(level), "osgx_bloomFine");
		upSS->addUniform(result.scatter);
		add(pass);

		coarser = up;
	}

	result.texture = coarser;

	return result;
}

Bloom Bloom::create(osg::Texture2D* hdr) {
	return create(hdr, Options{});
}

}
