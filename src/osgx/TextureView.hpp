#pragma once

#include "Core.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Camera>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/ref_ptr>

OSGX_ENABLE_WARNINGS

namespace osgx {

// ================================================================================================
// TextureView - draws one 2D texture over the whole viewport, for inspecting intermediate render
// targets (G-buffer attachments, AO, shadow maps, LUTs).
//
// A POST_RENDER, ABSOLUTE_RF osg::Camera with a fullscreen quad child, clearMask 0, depth test and
// face culling forced off, and event focus disabled. It starts hidden (nodeMask 0); show() picks
// the texture and how to display it, hide() turns it off again.
//
// It only draws. Hiding whatever would otherwise draw to the same pixels (e.g. the lighting pass)
// is the caller's job. The cameras that WRITE the shown texture must keep running: sampling an
// attachment nothing rendered into this frame shows undefined, camera-independent contents that
// look like a broken render pass.
//
// Render order: POST_RENDER, order 0. A tie with another POST_RENDER camera at the same order is
// broken by scene-graph order; call setRenderOrder() to place it explicitly.
// ================================================================================================
class TextureView: public osg::Camera {
public:
	// How a texel becomes a displayed color. Output alpha is always 1.
	enum class Mode {
		RGB,       // rgb as stored
		SRGB,      // linear rgb, sRGB-encoded (clamped to [0, 1]) - albedo, emissive, HDR color
		SIGNED,    // rgb * 0.5 + 0.5 - signed [-1, 1] data such as normals
		CHANNEL,   // one channel (getChannel(): 0=r, 1=g, 2=b, 3=a) as grayscale - scalar data
		VIEW_DEPTH // -z / getDepthScale() as grayscale - a view-space position texture
	};

	TextureView();

	// Shows `texture` (nullptr hides). `channel` is only read by Mode::CHANNEL and is clamped to
	// [0, 3].
	void show(osg::Texture2D* texture, Mode mode=Mode::RGB, unsigned int channel=0);

	// Hides the view (nodeMask 0) and releases the texture.
	void hide();

	bool isShown() const { return getNodeMask() != 0; }

	osg::Texture2D* getTexture() const { return _texture.get(); }
	Mode getMode() const { return _mode; }
	unsigned int getChannel() const { return _channel; }

	// The view-space distance that maps to white in Mode::VIEW_DEPTH. Default 1.
	void setDepthScale(float depthScale);
	float getDepthScale() const { return _depthScale; }

	// The fragment shader's uniforms: "osgx_textureView_mode" (int), "osgx_textureView_channel"
	// (int), "osgx_textureView_depthScale" (float). The sampler is "osgx_textureView_texture" on
	// unit 0.
	osg::Uniform* getModeUniform() const { return _modeUniform.get(); }
	osg::Uniform* getChannelUniform() const { return _channelUniform.get(); }
	osg::Uniform* getDepthScaleUniform() const { return _depthScaleUniform.get(); }

protected:
	~TextureView() override = default;

private:
	osg::ref_ptr<osg::Texture2D> _texture;
	osg::ref_ptr<osg::Uniform> _modeUniform;
	osg::ref_ptr<osg::Uniform> _channelUniform;
	osg::ref_ptr<osg::Uniform> _depthScaleUniform;

	Mode _mode = Mode::RGB;
	unsigned int _channel = 0;
	float _depthScale = 1.0f;
};

}
