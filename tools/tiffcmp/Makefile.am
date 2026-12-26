# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffcmp, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffcmp.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffcmp
noinst_LTLIBRARIES = libtool_tiffcmp.la
endif

libtool_tiffcmp_la_SOURCES = \
	compare.c \
	diff.c \
	options.c \
	tags.c \
	tiffcmp.h
libtool_tiffcmp_la_LIBADD = ../libtool_common.la

tiffcmp_SOURCES = main.c
tiffcmp_LDADD = libtool_tiffcmp.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
