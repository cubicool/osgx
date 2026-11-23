import numpy as np
import pytest

import osgx

from OpenSceneGraph import *
from OpenSceneGraph.GL import *

W, H = 128, 96
# A small square far above threshold on a field just below it.
SQUARE = (slice(8, 16), slice(8, 16))
BRIGHT = 20.0
FIELD = 0.5

def make_hdr_texture():
	image = osg.Image()

	image.allocateImage(W, H, 1, GL_RGBA, GL_FLOAT)

	texels = np.asarray(image).reshape(H, W, 4)

	texels[:] = (FIELD, FIELD, FIELD, 1.0)
	texels[SQUARE] = (BRIGHT, BRIGHT, BRIGHT, 1.0)

	texture = osg.Texture2D(image=image, internalFormat=GL_RGBA16F)

	# OSG would otherwise rescale the 128x96 image to 128x128 on first use.
	texture.resizeNonPowerOfTwoHint = False

	return texture

def test_create_structure():
	bloom = osgx.Bloom.create(make_hdr_texture(), osgx.Bloom.Options(levels=5, renderOrder=20))

	assert bloom.valid()
	assert bloom.texture.size == (W // 2, H // 2)
	# Prefilter + 4 downsamples + 4 upsamples.
	assert len(bloom.cameras) == 9
	assert [c.renderOrder[1] for c in bloom.cameras] == list(range(20, 29))
	assert all(c.renderOrder[0] == osg.Camera.RenderOrder.POST_RENDER for c in bloom.cameras)
	assert bloom.threshold.value == 1.0
	assert bloom.scatter.value == pytest.approx(0.7)

def test_levels_clamp_to_two_pixels():
	# 96 >> 6 = 1 < 2: level 5 would be 1 pixel tall, so 5 levels remain.
	bloom = osgx.Bloom.create(make_hdr_texture(), osgx.Bloom.Options(levels=20))

	assert len(bloom.cameras) == 2 * 5 - 1

def test_single_level_is_the_prefilter():
	bloom = osgx.Bloom.create(make_hdr_texture(), osgx.Bloom.Options(levels=1))

	assert len(bloom.cameras) == 1
	assert bloom.texture.size == (W // 2, H // 2)

def test_resize():
	bloom = osgx.Bloom.create(make_hdr_texture(), osgx.Bloom.Options(levels=3))

	bloom.resize(W * 2, H * 2)

	assert bloom.texture.size == (W, H)

def test_create_without_texture_is_invalid():
	assert not osgx.Bloom.create(None).valid()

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
	viewer.camera.clearColor = osg.Vec4(0.0, 0.0, 0.0, 1.0)

	# yield, not return: `context` must stay alive while the test renders.
	yield viewer

def render_bloom(viewer, options):
	bloom = osgx.Bloom.create(make_hdr_texture(), options)
	# After the bloom chain's POST_RENDER passes, so it shows this frame's result.
	view = osgx.TextureView(renderOrder=(osg.Camera.RenderOrder.POST_RENDER, 100))

	# Shown stretched over the window: window pixel (x, y) is HDR texel (x, y).
	view.show(bloom.texture)

	root = osg.Group()

	root.children.append(bloom.node)
	root.children.append(view)

	viewer.sceneData = root

	frames = []

	def read(ri):
		image = osg.Image()

		image.readPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE)

		frames.append(np.frombuffer(memoryview(image).tobytes(), dtype=np.uint8).reshape(H, W, 3))

	viewer.camera.finalDrawCallback = read
	viewer.frame()

	return frames[0].astype(np.int32)

def test_only_above_threshold_blooms(viewer):
	pixels = render_bloom(viewer, osgx.Bloom.Options(levels=2))

	# The square glows (clamped to 1.0 by the RGB view), and the glow spreads past its edge.
	assert pixels[12, 12].min() == 255
	assert pixels[12, 20].max() > 0
	# The below-threshold field contributes nothing.
	assert pixels[H - 8, W - 8].max() == 0

def test_threshold_follows_exposure(viewer):
	# +2 EV: the 0.5 field is 2.0 on screen, above the threshold of 1.
	pixels = render_bloom(viewer, osgx.Bloom.Options(levels=2, exposure=2.0))

	field = pixels[H - 8, W - 8]

	assert field.max() > 0
	# The output is unexposed again: about the field's own 0.5 (TonemapPass applies exposure).
	assert abs(field.mean() - 0.5 * 255) <= 4
