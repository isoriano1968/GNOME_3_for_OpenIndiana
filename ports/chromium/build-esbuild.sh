#!/bin/sh
# Builds esbuild 0.25.1 (the version of DevTools' esbuild node module) for
# illumos from the pristine Go module, verified by the Go checksum database.
# Needs developer/golang-127. Result: ../esbuild-0.25.1 next to the tree,
# which chromium-illumos-src.py puts in place of the Linux prebuilt.
#   build-esbuild.sh WORKDIR    (WORKDIR: the dir holding the Chromium tree)
set -e
V=0.25.1
W=${1:?usage: build-esbuild.sh WORKDIR}
T=$W/esbuild-build
export GOPATH=$T/gopath GOCACHE=$T/cache GOTOOLCHAIN=local GOFLAGS=-modcacherw
go mod download github.com/evanw/esbuild@v$V
cd $GOPATH/pkg/mod/github.com/evanw/esbuild@v$V
CGO_ENABLED=0 go build -trimpath -ldflags=-s -o $W/esbuild-$V ./cmd/esbuild
test "$($W/esbuild-$V --version)" = $V
rm -rf $T
echo "$W/esbuild-$V"
