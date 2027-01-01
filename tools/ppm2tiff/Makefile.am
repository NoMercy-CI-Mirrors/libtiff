# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# ppm2tiff, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_ppm2tiff.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = ppm2tiff
noinst_LTLIBRARIES = libtool_ppm2tiff.la
endif

libtool_ppm2tiff_la_SOURCES = \
	header.c \
	options.c \
	pack.c \
	ppm2tiff.h
libtool_ppm2tiff_la_LIBADD = ../libtool_common.la

ppm2tiff_SOURCES = main.c
ppm2tiff_LDADD = libtool_ppm2tiff.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
