import os

import pytest

import osgx

from OpenSceneGraph import *

if not hasattr(osgx, "gltf"):
	pytest.skip("osgx built without OSGX_BUILD_GLTF", allow_module_level=True)

GL_RGBA = 0x1908
GL_RG16F = 0x822F
GL_RGB16F = 0x881B
GL_RGB32F = 0x8815

def cube(size, internal_format, levels=0):
	texture = osg.TextureCubeMap()
	texture.size = size
	texture.internalFormat = internal_format
	texture.numMipmapLevels = levels

	return texture

def test_str_reports_each_map():
	lut = osg.Texture2D(size=(64, 64))
	lut.internalFormat = GL_RG16F

	environment = osgx.Environment(cube(256, GL_RGB32F, 9), cube(32, GL_RGB16F), lut)

	assert str(environment).split("\n") == [
		"specular: 256x256 x6, 9 mips, RGB32F",
		"diffuse: 32x32 x6, 1 mip, RGB16F",
		"brdfLUT: 64x64, 1 mip, RG16F",
	]

def test_str_unknown_format_is_hex():
	lut = osg.Texture2D(size=(16, 16))
	lut.internalFormat = GL_RGBA

	environment = osgx.Environment(cube(8, 0x1234), cube(8, GL_RGB32F), lut)

	assert str(environment).split("\n")[0] == "specular: 8x8 x6, 1 mip, 0x1234"

def test_str_empty_environment():
	assert str(osgx.Environment()).split("\n") == ["specular: none", "diffuse: none", "brdfLUT: none"]

@pytest.fixture
def bakes(tmp_path, monkeypatch):
	"""A working directory holding env/osgxtestenv.gltf (the osgx-environment layout), a non-manifest
	env/osgxtestfield.hdr and a loose osgxteststudio.gltf. The names must not exist on OSG_FILE_PATH,
	which osgDB searches before the working directory."""

	(tmp_path / "env").mkdir()
	(tmp_path / "env" / "osgxtestenv.gltf").write_text("{}")
	(tmp_path / "env" / "osgxtestfield.hdr").write_text("")
	(tmp_path / "osgxteststudio.gltf").write_text("{}")

	monkeypatch.chdir(tmp_path)

	return tmp_path

def real(path):
	return os.path.realpath(path)

@pytest.mark.parametrize(
	"name",
	("osgxtestenv", "osgxtestenv.gltf", "env/osgxtestenv.gltf", "other/osgxtestenv.hdr")
)
def test_find_environment_env_layout(bakes, name):
	found = osgx.gltf.findEnvironment(name)

	assert found is not None
	assert os.path.isabs(found)
	assert real(found) == real(bakes / "env" / "osgxtestenv.gltf")

def test_find_environment_as_given(bakes):
	studio = real(bakes / "osgxteststudio.gltf")

	assert real(osgx.gltf.findEnvironment("osgxteststudio.gltf")) == studio
	assert real(osgx.gltf.findEnvironment(studio)) == studio

def test_find_environment_only_accepts_gltf(bakes):
	# env/osgxtestfield.hdr exists, but is not a manifest.
	assert osgx.gltf.findEnvironment("osgxtestfield") is None

def test_find_environment_missing(bakes):
	assert osgx.gltf.findEnvironment("missing") is None

def data_path_environment(name):
	"""env/<name>.gltf in an OSG_FILE_PATH directory, or None."""

	for directory in os.environ.get("OSG_FILE_PATH", "").split(os.pathsep):
		path = os.path.join(directory, "env", name + ".gltf") if directory else ""

		if path and os.path.isfile(path): return path

	return None

def test_find_environment_existing_path_beats_data_path(tmp_path, monkeypatch):
	# osgDB searches OSG_FILE_PATH before the working directory; a path that exists as given wins.
	if not data_path_environment("papermill"): pytest.skip("no env/papermill.gltf on OSG_FILE_PATH")

	(tmp_path / "env").mkdir()
	(tmp_path / "env" / "papermill.gltf").write_text("{}")

	monkeypatch.chdir(tmp_path)

	local = real(tmp_path / "env" / "papermill.gltf")

	assert real(osgx.gltf.findEnvironment("env/papermill.gltf")) == local

def test_find_environment_on_data_path(tmp_path, monkeypatch):
	expected = data_path_environment("papermill")

	if not expected: pytest.skip("no env/papermill.gltf on OSG_FILE_PATH")

	monkeypatch.chdir(tmp_path)

	assert real(osgx.gltf.findEnvironment("papermill")) == real(expected)
