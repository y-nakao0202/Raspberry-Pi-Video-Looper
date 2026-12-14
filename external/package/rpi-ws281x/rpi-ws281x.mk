################################################################################
#
# rpi-ws281x
#
################################################################################

# Fetched with git at this commit, which fixes the contents. There is no
# .hash file: the tarball Buildroot makes from the clone depends on the
# tar and gzip of the build machine, and a hash that does not match stops
# the build.
RPI_WS281X_VERSION = 1ecd80b800cbd2664e1781ce616b06762fee677a
RPI_WS281X_SITE = https://github.com/jgarff/rpi_ws281x.git
RPI_WS281X_SITE_METHOD = git
RPI_WS281X_LICENSE = BSD-2-Clause
RPI_WS281X_LICENSE_FILES = LICENSE

# A static library, linked into the programs that use it
RPI_WS281X_INSTALL_STAGING = YES
RPI_WS281X_INSTALL_TARGET = NO

# BUILD_SHARED_LIBS=OFF: with BUILD_SHARED off, the project builds the
# kind of library BUILD_SHARED_LIBS asks for, and Buildroot passes ON.
# The shared one would not be in the image (INSTALL_TARGET = NO), and
# lss-light, linked against it, would not start.
# CMAKE_POLICY_VERSION_MINIMUM: the project asks for CMake 3.0, which
# CMake 4 no longer accepts. Older CMake ignores it.
RPI_WS281X_CONF_OPTS = \
	-DBUILD_SHARED=OFF \
	-DBUILD_SHARED_LIBS=OFF \
	-DBUILD_TEST=OFF \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5

$(eval $(cmake-package))
