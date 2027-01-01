# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# fax2ps, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_fax2ps.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = fax2ps
noinst_LTLIBRARIES = libtool_fax2ps.la
endif

libtool_fax2ps_la_SOURCES = \
	options.c \
	page.c \
	runs.c \
	select.c \
	fax2ps.h
libtool_fax2ps_la_LIBADD = ../libtool_common.la

fax2ps_SOURCES = main.c
fax2ps_LDADD = libtool_fax2ps.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
