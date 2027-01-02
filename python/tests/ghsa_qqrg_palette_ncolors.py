#!/usr/bin/env python
#
# Copyright (c) 2026 Hayaki Saito
#
# Permission is hereby granted, free of charge, to any person obtaining a copy of
# this software and associated documentation files (the "Software"), to deal in
# the Software without restriction, including without limitation the rights to
# use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
# the Software, and to permit persons to whom the Software is furnished to do so,
# subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.
#

import os
import sys
import ctypes
import ctypes.util


class FakeFunction(object):
    def __init__(self, callback):
        self.callback = callback
        self.argtypes = None
        self.restype = None

    def __call__(self, *args):
        return self.callback(*args)


class FakeSixel(object):
    def __init__(self):
        self.depths = {}
        self.encode_calls = []
        self.sixel_helper_compute_depth = FakeFunction(self.compute_depth)
        self.sixel_encoder_encode_bytes = FakeFunction(self.encode_bytes)

    def compute_depth(self, pixelformat):
        return self.depths.get(pixelformat, -1)

    def encode_bytes(self, encoder, buf, width, height, pixelformat,
                     palette, ncolors):
        self.encode_calls.append((encoder, buf, width, height, pixelformat,
                                  palette, ncolors))
        return 0


fake_sixel = FakeSixel()


# Stub the shared library loader so this wrapper validation test does not
# depend on an installed libsixel shared object.
def fake_find_library(name):
    if name != 'sixel':
        raise_assertion('unexpected library name')
    return 'libsixel-test-stub'


def fake_load_library(path):
    if path != 'libsixel-test-stub':
        raise_assertion('unexpected path')
    return fake_sixel


def raise_assertion(message):
    raise AssertionError(message)


ctypes.util.find_library = fake_find_library
ctypes.cdll.LoadLibrary = fake_load_library
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import libsixel

fake_sixel.depths[libsixel.SIXEL_PIXELFORMAT_PAL8] = 1


def encode(palette):
    libsixel.sixel_encoder_encode_bytes('encoder', '\x00', 1, 1,
                                        libsixel.SIXEL_PIXELFORMAT_PAL8,
                                        palette)


# GHSA-qqrg-r69p-fhhw: the C API reads ncolors * 3 bytes of the palette, so
# passing its length in bytes made the library read past the buffer.
for ncolors in (1, 2, 85, 86, 256):
    encode([1, 2, 3] * ncolors)
    palette, actual = fake_sixel.encode_calls[-1][5:7]
    if actual != ncolors or ctypes.sizeof(palette) != ncolors * 3:
        raise_assertion('ncolors is %d, expected %d' % (actual, ncolors))

encode(None)
if fake_sixel.encode_calls[-1][5:7] != (None, 0):
    raise_assertion('an absent palette has colors')

count = len(fake_sixel.encode_calls)
try:
    encode([1, 2, 3, 4])
except ValueError:
    pass
else:
    raise_assertion('a partial palette entry was accepted')
if len(fake_sixel.encode_calls) != count:
    raise_assertion('a partial palette entry reached the C library')
