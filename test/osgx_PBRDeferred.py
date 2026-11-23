import pytest

import osgx

from OpenSceneGraph import *

W, H = 64, 48

def make_sphere():
	return osg.ShapeDrawable(osg.Sphere(osg.Vec3(0, 0, 0), 1.0))

def assert_matrix_close(a, b, tolerance=1e-4):
	for r in range(4):
		for c in range(4):
			assert abs(a[r, c] - b[r, c]) < tolerance, f"[{r}, {c}]: {a} != {b}"

def test_gbuffer_owns_view_capture():
	gbuffer = osgx.PBRGBuffer.create(make_sphere(), W, H)

	assert gbuffer.valid()
	assert isinstance(gbuffer.view, osgx.ViewMatrixCallback)
	assert gbuffer.view.view.name == "osgx_gbufferViewMatrix"
	assert gbuffer.view.viewInverse.name == "osgx_gbufferViewMatrixInverse"

def test_lighting_pass_binds_gbuffer_view_uniforms():
	gbuffer = osgx.PBRGBuffer.create(make_sphere(), W, H)
	lighting = osgx.PBRLightingPass.create(gbuffer)

	assert lighting.valid()

	view = gbuffer.view.view
	view_inverse = gbuffer.view.viewInverse
	uniforms = lighting.node.stateSet.uniforms

	# The same uniform objects, not copies: one capture feeds every consumer.
	assert uniforms["osgx_gbufferViewMatrix"] is view
	assert uniforms["osgx_gbufferViewMatrixInverse"] is view_inverse

def make_headless_viewer(monkeypatch):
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
	viewer.camera.projectionMatrix = osg.Matrixd.perspective(30.0, W / H, 1.0, 100.0)

	return viewer, context

def test_gbuffer_view_follows_viewer_camera(monkeypatch):
	viewer, context = make_headless_viewer(monkeypatch)

	gbuffer = osgx.PBRGBuffer.create(make_sphere(), W, H)
	lighting = osgx.PBRLightingPass.create(gbuffer)

	root = osg.Group()

	root.children.append(gbuffer.gbuffer.camera)
	root.children.append(lighting.node)

	viewer.sceneData = root

	# No per-frame application wiring: each frame's capture matches that frame's view.
	for eye in (osg.Vec3d(0, -8, 0), osg.Vec3d(5, 3, 4)):
		viewer.camera.viewMatrix = osg.Matrixd.lookAt(eye, osg.Vec3d(0, 0, 0), osg.Vec3d(0, 0, 1))
		viewer.frame()

		assert_matrix_close(gbuffer.view.viewMatrix, viewer.camera.viewMatrix)
		assert_matrix_close(gbuffer.view.viewInverse.value, osg.Matrixd.inverse(viewer.camera.viewMatrix))

def test_lighting_pass_draws_to_the_window_by_default():
	gbuffer = osgx.PBRGBuffer.create(make_sphere(), W, H)
	lighting = osgx.PBRLightingPass.create(gbuffer)

	assert lighting.hdrTexture is None
	assert lighting.node.renderOrder[0] == osg.Camera.RenderOrder.POST_RENDER

	# No-op without an offscreen target.
	lighting.resize(W * 2, H * 2)

def test_lighting_pass_hdr_output():
	gbuffer = osgx.PBRGBuffer.create(make_sphere(), W, H)
	lighting = osgx.PBRLightingPass.create(gbuffer, osgx.PBRLightingPass.Options(hdrOutput=True))

	assert lighting.valid()
	assert lighting.hdrTexture is not None
	assert lighting.hdrTexture.size == (W, H)
	# POST_RENDER even offscreen: GTAO/CORTAO compute dispatches run before it.
	assert lighting.node.renderOrder[0] == osg.Camera.RenderOrder.POST_RENDER
	assert lighting.node.renderTargetImplementation[0] == osg.Camera.FRAME_BUFFER_OBJECT
	# Linear HDR regardless of `tonemap` (True by default).
	assert "OSGX_PBR_NO_TONEMAP" in lighting.node.stateSet.defines

	lighting.resize(W * 2, H * 2)

	assert lighting.hdrTexture.size == (W * 2, H * 2)
