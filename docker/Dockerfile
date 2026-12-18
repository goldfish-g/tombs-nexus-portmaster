# Builds Tombs Nexus for PortMaster: Linux handhelds on 64-bit ARM.
#
# The image runs on x86-64 and cross-compiles for aarch64, as the TRX port's
# does. TLS, HTTP and the small libraries are linked in statically, so the
# launcher needs nothing from the device but SDL2, which the device's own build
# provides; the image only carries an SDL2 to link against.

FROM ubuntu:24.04 AS base

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates \
        git \
        make \
        cmake \
        pkg-config \
        python3 \
        wget \
        unzip \
        xz-utils \
        gcc-14-aarch64-linux-gnu \
        libc6-dev-arm64-cross \
        binutils-aarch64-linux-gnu

# Debian 10's C library in place of Ubuntu's, so the launcher runs on
# PortMaster systems with glibc 2.28 and later: see old-glibc.sh.
COPY docker/old-glibc.sh /cross/old-glibc.sh
RUN /cross/old-glibc.sh

ENV CROSS=aarch64-linux-gnu
ENV CC=aarch64-linux-gnu-gcc-14
ENV AR=aarch64-linux-gnu-ar
ENV RANLIB=aarch64-linux-gnu-ranlib
ENV STRIP=aarch64-linux-gnu-strip
COPY docker/aarch64.cmake /cross/aarch64.cmake



# SDL2, only to link against: the launcher loads the device's own at run time.
FROM base AS sdl
RUN git clone --depth 1 --branch release-2.28.5 https://github.com/libsdl-org/SDL
RUN cd SDL && mkdir build && cd build \
    && ../configure --host=$CROSS --prefix=/ext --enable-shared --disable-static \
    && make -j"$(nproc)" && make install



# Mbed TLS, the long-term support branch
FROM base AS mbedtls
RUN git clone --depth 1 --branch v3.6.8 --recurse-submodules https://github.com/Mbed-TLS/mbedtls
RUN cd mbedtls \
    && cmake -S . -B build \
        -DCMAKE_TOOLCHAIN_FILE=/cross/aarch64.cmake \
        -DCMAKE_INSTALL_PREFIX=/ext \
        -DCMAKE_BUILD_TYPE=Release \
        -DENABLE_PROGRAMS=OFF \
        -DENABLE_TESTING=OFF \
        -DUSE_SHARED_MBEDTLS_LIBRARY=OFF \
        -DUSE_STATIC_MBEDTLS_LIBRARY=ON \
    && cmake --build build -j"$(nproc)" && cmake --install build



# curl, for HTTP and HTTPS only
FROM base AS curl
COPY --from=mbedtls /ext/ /ext/
RUN wget -q https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz \
    && tar xf curl-8.24.0.tar.xz
RUN cd curl-8.24.0 \
    && cmake -S . -B build \
        -DCMAKE_TOOLCHAIN_FILE=/cross/aarch64.cmake \
        -DCMAKE_INSTALL_PREFIX=/ext \
        -DCMAKE_PREFIX_PATH=/ext \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF \
        -DBUILD_STATIC_LIBS=ON \
        -DBUILD_CURL_EXE=OFF \
        -DBUILD_TESTING=OFF \
        -DBUILD_LIBCURL_DOCS=OFF \
        -DBUILD_MISC_DOCS=OFF \
        -DENABLE_CURL_MANUAL=OFF \
        -DCURL_USE_MBEDTLS=ON \
        -DCURL_USE_OPENSSL=OFF \
        -DCURL_USE_LIBPSL=OFF \
        -DCURL_USE_LIBSSH2=OFF \
        -DCURL_ZLIB=OFF \
        -DCURL_BROTLI=OFF \
        -DCURL_ZSTD=OFF \
        -DUSE_NGHTTP2=OFF \
        -DUSE_LIBIDN2=OFF \
        -DCURL_DISABLE_LDAP=ON \
        -DHTTP_ONLY=ON \
        -DENABLE_UNIX_SOCKETS=OFF \
    && cmake --build build -j"$(nproc)" && cmake --install build



# Single-file libraries and the assets the port ships, pinned
FROM base AS vendor
RUN mkdir -p /ext/src /ext/share \
    && git clone https://github.com/nothings/stb /tmp/stb \
    && git -C /tmp/stb checkout -q 21866938dc8288aec83f31bb02e655a0d3847cd7 \
    && cp /tmp/stb/stb_truetype.h /tmp/stb/stb_image.h /ext/src/ \
    && git clone --depth 1 --branch v1.7.19 https://github.com/DaveGamble/cJSON /tmp/cjson \
    && cp /tmp/cjson/cJSON.c /tmp/cjson/cJSON.h /ext/src/ \
    && git clone --depth 1 --branch v1.8.0 https://github.com/nayuki/QR-Code-generator /tmp/qr \
    && cp /tmp/qr/c/qrcodegen.c /tmp/qr/c/qrcodegen.h /ext/src/ \
    && wget -q -O /tmp/miniz.zip https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip \
    && unzip -q /tmp/miniz.zip -d /tmp/miniz \
    && cp /tmp/miniz/miniz.c /tmp/miniz/miniz.h /ext/src/ \
    && wget -q -O /ext/share/cacert.pem https://curl.se/ca/cacert-2026-12-03.pem \
    && wget -q -O '/ext/share/Alegreya.ttf' 'https://github.com/google/fonts/raw/main/ofl/alegreya/Alegreya%5Bwght%5D.ttf' \
    && wget -q -O /ext/share/OFL.txt https://github.com/google/fonts/raw/main/ofl/alegreya/OFL.txt



FROM base
COPY --from=sdl /ext/ /ext/
COPY --from=mbedtls /ext/ /ext/
COPY --from=curl /ext/ /ext/
COPY --from=vendor /ext/ /ext/
WORKDIR /app
