import numpy as np
import pytest

import osgx

from OpenSceneGraph import *
from OpenSceneGraph.GL import *

W, H = 32, 24
CLEAR = (0.1, 0.3, 0.2)

# One texel value exercising every mode: a negative channel (clamped by RGB/SRGB, remapped by
# SIGNED) and a negative z (VIEW_DEPTH reads -z).
TEXEL = (0.2, -0.5, -0.8, 0.6)
DEPTH_SCALE = 2.0

Mode = osgx.TextureView.Mode

def srgb(c):
	c = min(max(c, 0.0), 1.0)

	return c * 12.92 if c < 0.0031308 else 1.055 * c ** (1.0 / 2.4) - 0.055

def to_byte(c):
	return round(min(max(c, 0.0), 1.0) * 255)

def make_texture():
	img = osg.Image()

	img.allocateImage(4, 4, 1, GL_RGBA, GL_FLOAT)

	np.asarray(img)[:] = TEXEL

	return osg.Texture2D(
		image=img,
		internalFormat=GL_RGBA32F,
		filter=(osg.Texture.NEAREST, osg.Texture.NEAREST),
	)

def test_starts_hidden_with_named_uniforms():
	view = osgx.TextureView()

	assert isinstance(view, osg.Camera)
	assert not view.shown
	assert view.texture is None
	assert view.renderOrder == (osg.Camera.POST_RENDER, 0)
	assert view.modeUniform.name == "osgx_textureView_mode"
	assert view.channelUniform.name == "osgx_textureView_channel"
	assert view.depthScaleUniform.name == "osgx_textureView_depthScale"
	assert view.depthScale == 1.0

def test_show_and_hide():
	view = osgx.TextureView()
	tex = make_texture()

	view.show(tex, Mode.CHANNEL, 7)

	assert view.shown
	assert view.texture is tex
	assert view.mode == Mode.CHANNEL
	assert view.channel == 3
	assert view.modeUniform.value == int(Mode.CHANNEL)
	assert view.channelUniform.value == 3

	view.hide()

	assert not view.shown
	assert view.texture is None

	view.show(tex)
	view.show(None)

	assert not view.shown

def test_kwargs_constructor():
	view = osgx.TextureView(name="Debug", renderOrder=(osg.Camera.POST_RENDER, 3))

	assert view.name == "Debug"
	assert view.renderOrder == (osg.Camera.POST_RENDER, 3)

@pytest.fixture
def viewer(monkeypatch):
	if not hasattr(osgx, "headless") or not hasattr(osgx.headless, "createContext"):
		pytest.skip("osgx built without the osgx.headless Python binding")

	if not hasattr(osgx.platform, "createEGLWindow"):
		pytest.skip("osgx built without OSGX_WITH_EGL")

	monkeypatch.delenv("DISPLAY", raising=False)

	try:
		context = osgx.headless.createContext(W, H, None, osgx.headless.Backend.EGL)

	except RuntimeError as exc:
		pytest.skip(f"could not create a pbuffer context: {exc}")

	if not context.graphicsContext.valid():
		pytest.skip("no EGL device could create a pbuffer context")

	viewer = osgViewer.Viewer()

	viewer.threadingModel = osgViewer.ViewerBase.SingleThreaded
	viewer.camera.graphicsContext = context.graphicsContext
	viewer.camera.viewport = (0, 0, W, H)
	viewer.camera.clearColor = osg.Vec4(*CLEAR, 1.0)

	# yield, not return: `context` must stay alive while the test renders.
	yield viewer

def render_center(viewer, view):
	root = osg.Group()

	root.children.append(view)

	viewer.sceneData = root

	frames = []

	def read(ri):
		image = osg.Image()

		image.readPixels(W // 2, H // 2, 1, 1, GL_RGB, GL_UNSIGNED_BYTE)

		frames.append(tuple(memoryview(image).tobytes()))

	viewer.camera.finalDrawCallback = read
	viewer.frame()

	return frames[0]

r, g, b, a = TEXEL

@pytest.mark.parametrize("mode, channel, expected", (
	(Mode.RGB, 0, (r, g, b)),
	(Mode.SRGB, 0, tuple(srgb(c) for c in (r, g, b))),
	(Mode.SIGNED, 0, tuple(c * 0.5 + 0.5 for c in (r, g, b))),
	(Mode.CHANNEL, 0, (r, r, r)),
	(Mode.CHANNEL, 3, (a, a, a)),
	(Mode.VIEW_DEPTH, 0, (-b / DEPTH_SCALE,) * 3),
))
def test_modes_render(viewer, mode, channel, expected):
	view = osgx.TextureView()

	view.depthScale = DEPTH_SCALE
	view.show(make_texture(), mode, channel)

	pixel = render_center(viewer, view)

	assert all(abs(p - to_byte(e)) <= 1 for p, e in zip(pixel, expected)), f"{pixel} != {expected}"

def test_hidden_draws_nothing(viewer):
	view = osgx.TextureView()

	view.show(make_texture())
	view.hide()

	pixel = render_center(viewer, view)

	assert all(abs(p - to_byte(c)) <= 1 for p, c in zip(pixel, CLEAR))
