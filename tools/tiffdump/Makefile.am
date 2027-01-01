# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiffdump, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiffdump.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiffdump
noinst_LTLIBRARIES = libtool_tiffdump.la
endif

libtool_tiffdump_la_SOURCES = \
	dump.c \
	error.c \
	options.c \
	print.c \
	tiffdump.h
libtool_tiffdump_la_LIBADD = ../libtool_common.la

tiffdump_SOURCES = main.c
tiffdump_LDADD = libtool_tiffdump.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
