#include "osgx/Tonemap.hpp"
#include "osgx/IBL.hpp" // osgx::FULLSCREEN_VERT
#include "osgx/PBR.hpp"
#include "osgx/Shader.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/BlendFunc>
#include <osg/GL>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>

OSGX_ENABLE_WARNINGS

#include <sstream>
#include <stdexcept>
#include <string>

namespace osgx {

namespace {

// LAYER_UNIFORMS and LAYER_SUM are replaced with one line per layer.
constexpr const char TONEMAP_FRAG[] = R"GLSL(
#version 460 core

#pragma osgx::pbr TONEMAP_DECL

uniform sampler2D osgx_tonemapHDR;
uniform float osgx_exposure;
LAYER_UNIFORMS
in vec2 vUV;

out vec4 fragColor;

void main() {
	vec4 hdr = texture(osgx_tonemapHDR, vUV);
	vec3 color = hdr.rgb;
LAYER_SUM
	color *= exp2(osgx_exposure);
	color = osgx_Tonemap(color);
	color = pow(color, vec3(1.0 / 2.2));

	float covered = hdr.a > 0.0 ? 1.0 : 0.0;

	fragColor = vec4(color, covered);
}
)GLSL";

void replace(std::string& text, const std::string& token, const std::string& value) {
	text.replace(text.find(token), token.size(), value);
}

std::string fragmentSource(std::size_t layers) {
	std::ostringstream uniforms;
	std::ostringstream sum;

	for(std::size_t i = 0; i < layers; i++) {
		uniforms << "uniform sampler2D osgx_tonemapLayer" << i << ";" << std::endl;
		uniforms << "uniform float osgx_tonemapStrength" << i << ";" << std::endl;

		sum << "\tcolor += texture(osgx_tonemapLayer" << i << ", vUV).rgb * osgx_tonemapStrength"
			<< i << ";" << std::endl
		;
	}

	std::string src(TONEMAP_FRAG);

	replace(src, "LAYER_UNIFORMS", uniforms.str());
	replace(src, "LAYER_SUM", sum.str());

	return osgx::resolveShaderLibs(src);
}

}

bool TonemapPass::valid() const {
	return node.valid();
}

TonemapPass TonemapPass::create(osg::Texture2D* hdr, const Options& options) {
	TonemapPass result;

	if(!hdr) return result;

	auto program = osgx::make_nref<osg::Program>("osgx_TonemapPass");

	program->addShader(osgx::cachedShader(osg::Shader::VERTEX, osgx::FULLSCREEN_VERT));
	program->addShader(
		new osg::Shader(osg::Shader::FRAGMENT, fragmentSource(options.layers.size()))
	);

	osgx::applyHooks(program, options.hooks, {
		{osgx::Hook::Tonemap, osgx::cachedShader(
			osg::Shader::FRAGMENT, osgx::resolveShaderLibs(osgx::TONEMAP_HOOK_DEFAULT)
		)}
	});

	auto cam = osgx::make_ref<osg::Camera>();

	cam->setName("osgx_TonemapPass");
	cam->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
	cam->setRenderOrder(osg::Camera::POST_RENDER, RENDER_ORDER);
	cam->setClearMask(0);
	cam->setProjectionMatrix(osg::Matrix::identity());
	cam->setViewMatrix(osg::Matrix::identity());
	cam->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
	cam->setCullingMode(osg::Camera::NO_CULLING);
	cam->setAllowEventFocus(false);

	auto* ss = cam->getOrCreateStateSet();

	ss->setAttributeAndModes(program, osg::StateAttribute::ON);
	// Same reasoning as the lighting pass: a fullscreen quad has nothing to be depth-tested
	// against, and an inherited depth state can silently reject every fragment.
	ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF);
	ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
	// Premultiplied alpha: see the class comment.
	ss->setAttributeAndModes(
		new osg::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA), osg::StateAttribute::ON
	);
	ss->setTextureAttributeAndModes(0, hdr, osg::StateAttribute::ON);
	ss->addUniform(new osg::Uniform("osgx_tonemapHDR", 0));

	if(options.exposureUniform.valid()) {
		const auto* uniform = options.exposureUniform.get();

		if(uniform->getName() != EXPOSURE_UNIFORM || uniform->getType() != osg::Uniform::FLOAT) {
			throw std::invalid_argument(
				std::string("osgx::TonemapPass: exposureUniform must be a float named ")
				+ EXPOSURE_UNIFORM
			);
		}

		result.exposure = options.exposureUniform;
	}

	else result.exposure = new osg::Uniform(EXPOSURE_UNIFORM, options.exposure);

	ss->addUniform(result.exposure);

	for(std::size_t i = 0; i < options.layers.size(); i++) {
		const auto& layer = options.layers[i];
		const auto unit = static_cast<unsigned int>(i + 1);
		const auto index = std::to_string(i);

		ss->setTextureAttributeAndModes(unit, layer.texture, osg::StateAttribute::ON);
		ss->addUniform(
			new osg::Uniform(("osgx_tonemapLayer" + index).c_str(), static_cast<int>(unit))
		);

		auto strength = osgx::make_ref<osg::Uniform>(
			("osgx_tonemapStrength" + index).c_str(), layer.strength
		);

		ss->addUniform(strength);
		result.strengths.push_back(strength);
	}

	auto quad = osg::createTexturedQuadGeometry(
		osg::Vec3(-1, -1, 0), osg::Vec3(2, 0, 0), osg::Vec3(0, 2, 0)
	);
	auto geode = osgx::make_ref<osg::Geode>();

	geode->addDrawable(quad);
	cam->addChild(geode);

	result.node = cam;

	return result;
}

TonemapPass TonemapPass::create(osg::Texture2D* hdr) {
	return create(hdr, Options{});
}

}
