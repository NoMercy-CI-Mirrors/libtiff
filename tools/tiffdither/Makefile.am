# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffdither, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffdither.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffdither
noinst_LTLIBRARIES = libtool_tiffdither.la
endif

libtool_tiffdither_la_SOURCES = \
	dither.c \
	options.c \
	tiffdither.h
libtool_tiffdither_la_LIBADD = ../libtool_common.la

tiffdither_SOURCES = main.c
tiffdither_LDADD = libtool_tiffdither.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
