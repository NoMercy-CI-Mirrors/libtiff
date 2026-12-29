# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffcrop, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffcrop.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffcrop
noinst_LTLIBRARIES = libtool_tiffcrop.la
endif

libtool_tiffcrop_la_SOURCES = \
	combine.c \
	dump.c \
	extract.c \
	geometry.c \
	init.c \
	mirror.c \
	options.c \
	read.c \
	regions.c \
	rotate.c \
	sizes.c \
	write.c \
	tiffcrop.h
libtool_tiffcrop_la_LIBADD = ../libtool_common.la

tiffcrop_SOURCES = main.c
tiffcrop_LDADD = libtool_tiffcrop.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
