# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# pal2rgb, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_pal2rgb.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = pal2rgb
noinst_LTLIBRARIES = libtool_pal2rgb.la
endif

libtool_pal2rgb_la_SOURCES = \
	cmap.c \
	options.c \
	tags.c \
	pal2rgb.h
libtool_pal2rgb_la_LIBADD = ../libtool_common.la

pal2rgb_SOURCES = main.c
pal2rgb_LDADD = libtool_pal2rgb.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
