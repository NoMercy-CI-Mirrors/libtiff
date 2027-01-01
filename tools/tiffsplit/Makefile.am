# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffsplit, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffsplit.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffsplit
noinst_LTLIBRARIES = libtool_tiffsplit.la
endif

libtool_tiffsplit_la_SOURCES = \
	alloc.c \
	copy.c \
	filename.c \
	tiffsplit.h
libtool_tiffsplit_la_LIBADD = ../libtool_common.la

tiffsplit_SOURCES = main.c
tiffsplit_LDADD = libtool_tiffsplit.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
