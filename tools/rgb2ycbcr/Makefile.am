# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# rgb2ycbcr, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_rgb2ycbcr.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

# rgb2ycbcr is not installed.  It is built for the tests; its library, which
# the unit tests of its modules also link, is built with the rest.
EXTRA_PROGRAMS = rgb2ycbcr
noinst_LTLIBRARIES = libtool_rgb2ycbcr.la

if TIFF_TESTS
check_PROGRAMS = rgb2ycbcr
endif

libtool_rgb2ycbcr_la_SOURCES = \
	convert.c \
	luma.c \
	options.c \
	raster.c \
	rgb2ycbcr.h
libtool_rgb2ycbcr_la_LIBADD = ../libtool_common.la

rgb2ycbcr_SOURCES = main.c
rgb2ycbcr_LDADD = libtool_rgb2ycbcr.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
