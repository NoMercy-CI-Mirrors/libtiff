# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffmedian, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffmedian.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffmedian
noinst_LTLIBRARIES = libtool_tiffmedian.la
endif

libtool_tiffmedian_la_SOURCES = \
	boxes.c \
	colormap.c \
	options.c \
	quant.c \
	tiffmedian.h
libtool_tiffmedian_la_LIBADD = ../libtool_common.la

tiffmedian_SOURCES = main.c
tiffmedian_LDADD = libtool_tiffmedian.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
