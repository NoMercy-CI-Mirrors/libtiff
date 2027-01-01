# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffcp, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffcp.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffcp
noinst_LTLIBRARIES = libtool_tiffcp.la
endif

libtool_tiffcp_la_SOURCES = \
	alloc.c \
	buffer.c \
	copy.c \
	directory.c \
	exif.c \
	input.c \
	options.c \
	tags.c \
	tiffcp.h
libtool_tiffcp_la_LIBADD = ../libtool_common.la

tiffcp_SOURCES = main.c
tiffcp_LDADD = libtool_tiffcp.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
