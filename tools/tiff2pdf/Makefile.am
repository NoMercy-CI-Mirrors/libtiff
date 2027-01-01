# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# tiff2pdf, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the convenience library libtool_tiff2pdf.la, which the unit tests
# also link.

EXTRA_DIST = CMakeLists.txt

AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_srcdir)/port \
	-I$(top_srcdir)/tools -I$(srcdir)

if HAVE_RPATH
AM_LDFLAGS = $(LIBDIR)
endif

if TIFF_TOOLS
bin_PROGRAMS = tiff2pdf
noinst_LTLIBRARIES = libtool_tiff2pdf.la
endif

libtool_tiff2pdf_la_SOURCES = \
	image.c \
	io.c \
	jpeg.c \
	options.c \
	page.c \
	pdf.c \
	read.c \
	sample.c \
	size.c \
	t2p.c \
	xobject.c \
	tiff2pdf.h
libtool_tiff2pdf_la_LIBADD = ../libtool_common.la

tiff2pdf_SOURCES = main.c
tiff2pdf_LDADD = libtool_tiff2pdf.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la
