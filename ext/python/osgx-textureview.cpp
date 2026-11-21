#include "osgx-python.hpp"
#include "osgx/TextureView.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Camera>
#include <osg/Texture2D>

OSGX_ENABLE_WARNINGS

// Keyword arguments chain into osg.Camera's own kwargs handling, the same as osgx.RTT (see
// osgx-rtt.cpp).
namespace pybind11x {
template<> struct kwargs_base<osgx::TextureView> { using type = osg::Camera; };
}

namespace osgx_python {

void bind_textureview(py::module_& m) {
	py::class_<osgx::TextureView, osg::Camera, osg::ref_ptr<osgx::TextureView>> view(
		m,
		"TextureView",
		"Draws one 2D texture over the whole viewport, for inspecting intermediate render targets "
		"(G-buffer attachments, AO, shadow maps, LUTs). A POST_RENDER, ABSOLUTE_RF osg.Camera that "
		"starts hidden; show() picks the texture and display mode, hide() turns it off. It only "
		"draws: hiding whatever else draws to the same pixels (e.g. the lighting pass) is the "
		"caller's job, and the cameras that write the shown texture must keep running."
	);

	py::enum_<osgx::TextureView::Mode>(view, "Mode", "How a texel becomes a displayed color.")
		.value("RGB", osgx::TextureView::Mode::RGB, "rgb as stored")
		.value(
			"SRGB",
			osgx::TextureView::Mode::SRGB,
			"linear rgb, sRGB-encoded (clamped to [0, 1]) - albedo, emissive, HDR color"
		)
		.value("SIGNED", osgx::TextureView::Mode::SIGNED, "rgb * 0.5 + 0.5 - signed data such as normals")
		.value(
			"CHANNEL",
			osgx::TextureView::Mode::CHANNEL,
			"one channel (0=r, 1=g, 2=b, 3=a) as grayscale - scalar data"
		)
		.value(
			"VIEW_DEPTH",
			osgx::TextureView::Mode::VIEW_DEPTH,
			"-z / depthScale as grayscale - a view-space position texture"
		)
	;

	view
		.def(
			py::init(pyx::kwargs_ctor<osgx::TextureView>()),
			"Keyword arguments are applied via osg.Camera's kwargs handling, e.g. "
			"osgx.TextureView(renderOrder=(osg.Camera.POST_RENDER, 1))."
		)
		.def(
			"show",
			&osgx::TextureView::show,
			"texture"_a,
			"mode"_a=osgx::TextureView::Mode::RGB,
			"channel"_a=0u,
			"Shows `texture` (None hides). `channel` is only read by Mode.CHANNEL and is clamped to "
			"[0, 3]."
		)
		.def("hide", &osgx::TextureView::hide, "Hides the view (nodeMask 0) and releases the texture.")
		.def_property_readonly("shown", &osgx::TextureView::isShown)
		.def_property_readonly("texture", &osgx::TextureView::getTexture)
		.def_property_readonly("mode", &osgx::TextureView::getMode)
		.def_property_readonly("channel", &osgx::TextureView::getChannel)
		.def_property(
			"depthScale",
			&osgx::TextureView::getDepthScale,
			&osgx::TextureView::setDepthScale,
			"The view-space distance that maps to white in Mode.VIEW_DEPTH. Default 1."
		)
		.def_property_readonly("modeUniform", &osgx::TextureView::getModeUniform)
		.def_property_readonly("channelUniform", &osgx::TextureView::getChannelUniform)
		.def_property_readonly("depthScaleUniform", &osgx::TextureView::getDepthScaleUniform)
	;
}

}
