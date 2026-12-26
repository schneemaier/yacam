IMAGE := yacam/yacam:latest

.PHONY: build shell firmware-128 firmware-pan firmware-64

build:
	docker build -t $(IMAGE) .

shell: build
	docker compose up -d
	docker compose exec builder bash

firmware-128: build
	docker run --rm -v "$(CURDIR):/src" -v yacam_buildroot_dl:/yacam/build/buildroot-2016.02/dl $(IMAGE) /src/buildscripts/build_buildroot.sh 128

firmware-pan: build
	docker run --rm -v "$(CURDIR):/src" -v yacam_buildroot_dl:/yacam/build/buildroot-2016.02/dl $(IMAGE) /src/buildscripts/build_buildroot.sh PAN

firmware-64: build
	docker run --rm -v "$(CURDIR):/src" -v yacam_buildroot_dl:/yacam/build/buildroot-2016.02/dl $(IMAGE) /src/buildscripts/build_buildroot.sh 64
