# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffinfo, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffinfo.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffinfo
noinst_LTLIBRARIES = libtool_tiffinfo.la
endif

libtool_tiffinfo_la_SOURCES = \
	data.c \
	error.c \
	info.c \
	options.c \
	rawdata.c \
	tiffinfo.h
libtool_tiffinfo_la_LIBADD = ../libtool_common.la

tiffinfo_SOURCES = main.c
tiffinfo_LDADD = libtool_tiffinfo.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
