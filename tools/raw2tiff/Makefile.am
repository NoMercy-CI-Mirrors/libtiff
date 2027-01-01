# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# raw2tiff, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_raw2tiff.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = raw2tiff
noinst_LTLIBRARIES = libtool_raw2tiff.la
endif

libtool_raw2tiff_la_SOURCES = \
	guess.c \
	options.c \
	swab.c \
	raw2tiff.h
libtool_raw2tiff_la_LIBADD = ../libtool_common.la

raw2tiff_SOURCES = main.c
raw2tiff_LDADD = libtool_raw2tiff.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
