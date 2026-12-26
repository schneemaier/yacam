FROM ubuntu:16.04

ENV DEBIAN_FRONTEND=noninteractive \
    FORCE_UNSAFE_CONFIGURE=1 \
    LANG=en_US.UTF-8 \
    LC_ALL=en_US.UTF-8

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
      wget \
      curl \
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
    rm -rf /var/lib/apt/lists/*

# Fix expired DST Root CA X3 on Ubuntu 16.04 so Let's Encrypt HTTPS downloads work
RUN sed -i '/mozilla\/DST_Root_CA_X3.crt/s/^/!/' /etc/ca-certificates.conf && \
    update-ca-certificates --fresh

RUN locale-gen --no-purge en_US.UTF-8

# Allow git commands against mounted /src regardless of host UID
RUN git config --global --add safe.directory /src

RUN mkdir -p /yacam/build
WORKDIR /yacam/build

RUN wget -q https://buildroot.org/downloads/buildroot-2016.02.tar.gz && \
    tar xf buildroot-2016.02.tar.gz && \
    rm -f buildroot-2016.02.tar.gz

WORKDIR /yacam/build/buildroot-2016.02
