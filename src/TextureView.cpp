#include "osgx/TextureView.hpp"
#include "osgx/IBL.hpp" // osgx::FULLSCREEN_VERT
#include "osgx/Shader.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/GL>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>

OSGX_ENABLE_WARNINGS

#include <algorithm>

namespace osgx {

namespace {

// Mode values match TextureView::Mode's declaration order.
constexpr const char TEXTURE_VIEW_FRAG[] = R"GLSL(
#version 460 core

uniform sampler2D osgx_textureView_texture;
uniform int osgx_textureView_mode;
uniform int osgx_textureView_channel;
uniform float osgx_textureView_depthScale;

in vec2 vUV;

out vec4 fragColor;

vec3 encodeSRGB(vec3 c) {
	c = clamp(c, 0.0, 1.0);

	return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
	vec4 s = texture(osgx_textureView_texture, vUV);
	vec3 c = s.rgb;

	if(osgx_textureView_mode == 1) c = encodeSRGB(s.rgb);

	else if(osgx_textureView_mode == 2) c = s.rgb * 0.5 + 0.5;

	else if(osgx_textureView_mode == 3) c = vec3(s[osgx_textureView_channel]);

	else if(osgx_textureView_mode == 4) c = vec3(clamp(-s.z / osgx_textureView_depthScale, 0.0, 1.0));

	fragColor = vec4(c, 1.0);
}
)GLSL";

}

TextureView::TextureView():
_modeUniform(new osg::Uniform("osgx_textureView_mode", 0)),
_channelUniform(new osg::Uniform("osgx_textureView_channel", 0)),
_depthScaleUniform(new osg::Uniform("osgx_textureView_depthScale", 1.0f)) {
	setName("osgx_TextureView");
	setReferenceFrame(osg::Transform::ABSOLUTE_RF);
	setRenderOrder(osg::Camera::POST_RENDER);
	setClearMask(0);
	setProjectionMatrix(osg::Matrix::identity());
	setViewMatrix(osg::Matrix::identity());
	setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
	setCullingMode(osg::Camera::NO_CULLING);
	setAllowEventFocus(false);
	setNodeMask(0);

	auto* ss = getOrCreateStateSet();

	// show()/hide()/setDepthScale() change the texture and uniforms between frames.
	ss->setDataVariance(osg::Object::DYNAMIC);
	ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
	ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);

	auto program = osgx::make_nref<osg::Program>("osgx_TextureView");

	program->addShader(osgx::cachedShader(osg::Shader::VERTEX, osgx::FULLSCREEN_VERT));
	program->addShader(new osg::Shader(osg::Shader::FRAGMENT, TEXTURE_VIEW_FRAG));

	ss->setAttributeAndModes(program, osg::StateAttribute::ON);
	ss->addUniform(new osg::Uniform("osgx_textureView_texture", 0));
	ss->addUniform(_modeUniform.get());
	ss->addUniform(_channelUniform.get());
	ss->addUniform(_depthScaleUniform.get());

	auto quad = osg::createTexturedQuadGeometry(
		osg::Vec3(-1, -1, 0), osg::Vec3(2, 0, 0), osg::Vec3(0, 2, 0)
	);
	auto geode = osgx::make_ref<osg::Geode>();

	geode->addDrawable(quad);
	addChild(geode);
}

void TextureView::show(osg::Texture2D* texture, Mode mode, unsigned int channel) {
	if(!texture) {
		hide();

		return;
	}

	_texture = texture;
	_mode = mode;
	_channel = std::min(channel, 3u);

	getOrCreateStateSet()->setTextureAttributeAndModes(0, texture, osg::StateAttribute::ON);

	_modeUniform->set(static_cast<int>(_mode));
	_channelUniform->set(static_cast<int>(_channel));

	setNodeMask(0xffffffff);
}

void TextureView::hide() {
	setNodeMask(0);

	if(_texture.valid()) getOrCreateStateSet()->removeTextureAttribute(0, _texture.get());

	_texture = nullptr;
}

void TextureView::setDepthScale(float depthScale) {
	_depthScale = depthScale;

	_depthScaleUniform->set(_depthScale);
}

}
