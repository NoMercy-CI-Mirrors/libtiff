# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiff2ps, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiff2ps.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiff2ps
noinst_LTLIBRARIES = libtool_tiff2ps.la
endif

libtool_tiff2ps_la_SOURCES = \
	ascii85.c \
	convert.c \
	dsc.c \
	image.c \
	layout.c \
	level1.c \
	level2.c \
	options.c \
	tiff2ps.h
libtool_tiff2ps_la_LIBADD = ../libtool_common.la

tiff2ps_SOURCES = main.c
tiff2ps_LDADD = libtool_tiff2ps.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
