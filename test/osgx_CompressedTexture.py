import pytest

import osgx

# (linear, sRGB) internal formats: DXT1 without and with alpha, DXT3, DXT5, BC7.
FORMATS = (
	(0x83F0, 0x8C4C),
	(0x83F1, 0x8C4D),
	(0x83F2, 0x8C4E),
	(0x83F3, 0x8C4F),
	(0x8E8C, 0x8E8D),
)

@pytest.mark.parametrize("linear, srgb", FORMATS)
def test_format_for_color_space(linear, srgb):
	# Either variant may come in: a DDS file can already say sRGB.
	for given in (linear, srgb):
		assert osgx.compressedFormatFor(given, True) == srgb
		assert osgx.compressedFormatFor(given, False) == linear

@pytest.mark.parametrize("other", (
	0x1908, # GL_RGBA
	0x8DBD, # GL_COMPRESSED_RG_RGTC2 (BC5), which has no sRGB variant
))
def test_other_formats_are_unchanged(other):
	assert osgx.compressedFormatFor(other, True) == other
	assert osgx.compressedFormatFor(other, False) == other

@pytest.mark.parametrize("linear, srgb", FORMATS)
def test_only_bptc_is_bc7(linear, srgb):
	assert osgx.isBC7(linear) == osgx.isBC7(srgb) == (linear == 0x8E8C)
