# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiff2bw, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiff2bw.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiff2bw
noinst_LTLIBRARIES = libtool_tiff2bw.la
endif

libtool_tiff2bw_la_SOURCES = \
	convert.c \
	options.c \
	tags.c \
	tiff2bw.h
libtool_tiff2bw_la_LIBADD = ../libtool_common.la

tiff2bw_SOURCES = main.c
tiff2bw_LDADD = libtool_tiff2bw.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
