FROM alpine:3.21 AS nettools

# Bundle modern TLS 1.3-capable GNU wget, curl, and up-to-date CA certificates
# so Ubuntu 16.04 can download from modern HTTPS hosts (buildroot.org, kernel.org, etc.)
# without touching Ubuntu 16.04's glibc 2.23 / GCC 5.4 host toolchain required by Buildroot 2016.02.
RUN apk add --no-cache ca-certificates wget curl && \
    mkdir -p /opt/nettools/bin /opt/nettools/lib /yacam/build && \
    cp /usr/bin/wget /usr/bin/curl /opt/nettools/bin/ && \
    cp -a /lib/ld-musl-*.so* /opt/nettools/lib/ && \
    cp /etc/ssl/certs/ca-certificates.crt /opt/nettools/ca-certificates.crt && \
    for bin in /usr/bin/wget /usr/bin/curl; do \
      ldd "$bin" | awk '/=> \// {print $3}' | xargs -r -I{} cp -Lf {} /opt/nettools/lib/; \
    done && \
    wget -q -O /yacam/build/buildroot-2016.02.tar.gz https://buildroot.org/downloads/buildroot-2016.02.tar.gz && \
    tar -xzf /yacam/build/buildroot-2016.02.tar.gz -C /yacam/build && \
    rm -f /yacam/build/buildroot-2016.02.tar.gz

FROM ubuntu:16.04

ENV DEBIAN_FRONTEND=noninteractive \
    FORCE_UNSAFE_CONFIGURE=1

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
      build-essential \
      git \
      autoconf \
      automake \
      libtool \
      cmake \
      pkg-config \
      perl \
      gawk \
      bison \
      flex \
      python \
      python3 \
      python-lzma \
      unzip \
      cpio \
      ca-certificates \
      locales \
      lzop \
      bc \
      file \
      rsync \
      patch \
      bzip2 \
      xz-utils \
      zlib1g-dev \
      libssl-dev \
      libncurses5-dev \
      texinfo \
      subversion \
      vim \
      nano && \
    rm -rf /var/lib/apt/lists/* && \
    locale-gen --no-purge en_US.UTF-8

ENV LANG=en_US.UTF-8 \
    LC_ALL=en_US.UTF-8

# Install fresh CA bundle, modern TLS 1.3 wget/curl wrappers, and Buildroot 2016.02
COPY --from=nettools /opt/nettools /opt/nettools
COPY --from=nettools /yacam/build/buildroot-2016.02 /yacam/build/buildroot-2016.02

RUN cp /opt/nettools/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt && \
    printf '#!/bin/sh\nexport SSL_CERT_FILE=/opt/nettools/ca-certificates.crt\nexec /opt/nettools/lib/ld-musl-x86_64.so.1 --library-path /opt/nettools/lib /opt/nettools/bin/wget "$@"\n' > /usr/local/bin/wget && \
    printf '#!/bin/sh\nexport SSL_CERT_FILE=/opt/nettools/ca-certificates.crt\nexport CURL_CA_BUNDLE=/opt/nettools/ca-certificates.crt\nexec /opt/nettools/lib/ld-musl-x86_64.so.1 --library-path /opt/nettools/lib /opt/nettools/bin/curl "$@"\n' > /usr/local/bin/curl && \
    chmod +x /usr/local/bin/wget /usr/local/bin/curl && \
    ln -sf /usr/local/bin/wget /usr/bin/wget && \
    ln -sf /usr/local/bin/curl /usr/bin/curl && \
    git config --global --add safe.directory /src && \
    git config --global http.sslCAInfo /opt/nettools/ca-certificates.crt

# Verify HTTPS downloads (wget/curl) and git HTTPS work cleanly
RUN wget --version | head -n 1 && \
    curl --version | head -n 1 && \
    wget -q --spider https://buildroot.org/downloads/buildroot-2016.02.tar.gz && \
    git ls-remote https://github.com/schneemaier/ingenic_videocap.git HEAD

WORKDIR /yacam/build/buildroot-2016.02
