import numpy as np
import pytest

import osgx

from OpenSceneGraph import *
from OpenSceneGraph.GL import *

W, H = 64, 48
CLEAR = (0.1, 0.3, 0.2)

def make_hdr_texture():
	return osg.Texture2D(size=(W, H), internalFormat=GL_RGBA16F)

def test_create_structure():
	layer = osgx.TonemapPass.Layer(make_hdr_texture(), 0.25)
	options = osgx.TonemapPass.Options(exposure=1.5, layers=[layer])
	tonemap = osgx.TonemapPass.create(make_hdr_texture(), options)

	assert tonemap.valid()
	assert tonemap.node.renderOrder[0] == osg.Camera.RenderOrder.POST_RENDER
	assert tonemap.node.renderOrder[1] == osgx.TonemapPass.RENDER_ORDER
	assert tonemap.exposure.value == 1.5
	assert len(tonemap.strengths) == 1
	assert tonemap.strengths[0].value == 0.25

def test_shared_exposure_uniform():
	bloom = osgx.Bloom.create(make_hdr_texture(), osgx.Bloom.Options(exposure=2.0))
	options = osgx.TonemapPass.Options(exposure=5.0, exposureUniform=bloom.exposure)
	tonemap = osgx.TonemapPass.create(make_hdr_texture(), options)

	assert tonemap.exposure is bloom.exposure
	assert tonemap.exposure.name == osgx.TonemapPass.EXPOSURE_UNIFORM
	# Options.exposure is ignored when a uniform is given.
	assert tonemap.exposure.value == 2.0

def test_exposure_uniform_must_match_the_shader_name():
	options = osgx.TonemapPass.Options(exposureUniform=osg.Uniform("exposure", 1.0))

	with pytest.raises(ValueError):
		osgx.TonemapPass.create(make_hdr_texture(), options)

def test_create_without_texture_is_invalid():
	assert not osgx.TonemapPass.create(None).valid()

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
	viewer.camera.projectionMatrix = osg.Matrixd.perspective(30.0, W / H, 1.0, 100.0)
	viewer.camera.viewMatrix = osg.Matrixd.lookAt(
		osg.Vec3d(0, -6, 0), osg.Vec3d(0, 0, 0), osg.Vec3d(0, 0, 1)
	)

	# yield, not return: `context` must stay alive while the test renders.
	yield viewer

def make_scene():
	"""A lit, partly emissive sphere bright enough to exercise the tone curve's shoulder."""
	sphere = osg.Geode(drawables=[osg.ShapeDrawable(osg.Sphere(osg.Vec3(0, 0, 0), 1.0))])

	material = osgx.Material()

	material.baseColor = osg.Vec4(0.8, 0.5, 0.3, 1.0)
	material.metallic = 0.0
	material.roughness = 0.4
	material.emissiveFactor = osg.Vec3(0.6, 0.2, 0.0)

	sphere.stateSet.attributes.append(material)

	lights = osgx.LightSet()

	lights.setDirectional(0, osg.Vec3(-0.5, 1.0, -0.5), osg.Vec3(1.0, 0.9, 0.8), 6.0)

	return sphere, lights

def render(viewer, hdr_output, exposure=0.0):
	sphere, lights = make_scene()
	gbuffer = osgx.PBRGBuffer.create(sphere, W, H)
	options = osgx.PBRLightingPass.Options(hdrOutput=hdr_output)
	lighting = osgx.PBRLightingPass.create(gbuffer, options)

	root = osg.Group()

	root.stateSet.attributes.append(lights)
	root.children.append(gbuffer.gbuffer.camera)
	root.children.append(lighting.node)

	if hdr_output:
		tonemap = osgx.TonemapPass.create(
			lighting.hdrTexture, osgx.TonemapPass.Options(exposure=exposure)
		)

		root.children.append(tonemap.node)

	viewer.sceneData = root

	frames = []

	def read(ri):
		image = osg.Image()

		image.readPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE)

		frames.append(np.frombuffer(memoryview(image).tobytes(), dtype=np.uint8).reshape(H, W, 3))

	viewer.camera.finalDrawCallback = read
	viewer.frame()

	return frames[0].astype(np.int32)

def test_matches_window_lighting(viewer):
	window = render(viewer, False)
	chained = render(viewer, True)

	# Something was actually lit, and the background shows the clear color in both.
	assert window[H // 2, W // 2].max() > 100
	assert np.abs(chained[0, 0] - np.array([round(c * 255) for c in CLEAR])).max() <= 1
	# The RGBA16F intermediate costs at most one 8-bit step.
	assert np.abs(window - chained).max() <= 1

def test_exposure_brightens(viewer):
	base = render(viewer, True)
	brighter = render(viewer, True, exposure=1.0)

	center = (H // 2, W // 2)

	assert brighter[center].sum() > base[center].sum()
	# Background is untouched by exposure.
	assert np.abs(brighter[0, 0] - base[0, 0]).max() == 0
