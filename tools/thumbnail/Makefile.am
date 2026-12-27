# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# thumbnail, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_thumbnail.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

# thumbnail is not installed.  It is built for the tests; its library, which
# the unit tests of its modules also link, is built with the rest.
EXTRA_PROGRAMS = thumbnail
noinst_LTLIBRARIES = libtool_thumbnail.la

if TIFF_TESTS
check_PROGRAMS = thumbnail
endif

libtool_thumbnail_la_SOURCES = \
	copy.c \
	generate.c \
	options.c \
	scale.c \
	tags.c \
	thumbnail.h
libtool_thumbnail_la_LIBADD = ../libtool_common.la

thumbnail_SOURCES = main.c
thumbnail_LDADD = libtool_thumbnail.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
