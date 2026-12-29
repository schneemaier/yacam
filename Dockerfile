FROM ubuntu:24.04

ARG BUILDROOT_VERSION=2025.02.9

ENV DEBIAN_FRONTEND=noninteractive \
    FORCE_UNSAFE_CONFIGURE=1 \
    LANG=en_US.UTF-8 \
    LC_COLLATE=C

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
      build-essential \
      git \
      wget \
      curl \
      ca-certificates \
      autoconf \
      automake \
      libtool \
      cmake \
      pkg-config \
      perl \
      gawk \
      bison \
      flex \
      python3 \
      unzip \
      cpio \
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
      libncurses-dev \
      texinfo \
      vim \
      nano && \
    rm -rf /var/lib/apt/lists/* && \
    locale-gen en_US.UTF-8

RUN mkdir -p /yacam/build && \
    wget -q -O /tmp/buildroot.tar.xz "https://buildroot.org/downloads/buildroot-${BUILDROOT_VERSION}.tar.xz" && \
    tar -xJf /tmp/buildroot.tar.xz -C /yacam/build && \
    mv "/yacam/build/buildroot-${BUILDROOT_VERSION}" /yacam/build/buildroot && \
    rm -f /tmp/buildroot.tar.xz && \
    git config --global --add safe.directory /src

WORKDIR /yacam/build/buildroot
