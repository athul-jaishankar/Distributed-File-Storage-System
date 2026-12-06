# syntax=docker/dockerfile:1
#
# Multi-stage build: compile + unit-test in `builder`, ship only binaries and
# the shared libraries they need in `runtime`.
#
# Pinned toolchain: Ubuntu 24.04 (noble) packages ->
#   gRPC 1.51.x, Protobuf 3.21.x, OpenSSL 3.0.x, CMake 3.28.x, GCC 13.x

FROM ubuntu:24.04 AS builder
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake pkg-config python3 \
        libssl-dev libgrpc++-dev libprotobuf-dev \
        protobuf-compiler protobuf-compiler-grpc \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDFS_REQUIRE_GRPC=ON \
    && cmake --build build -j"$(nproc)" \
    && ctest --test-dir build --output-on-failure

# Collect executables plus every non-glibc shared library they link against.
RUN mkdir -p /out/bin /out/lib \
    && cp build/file-server build/file-client build/protocol-probe /out/bin/ \
    && for b in /out/bin/*; do ldd "$b" | awk '/=> \// {print $3}'; done | sort -u \
       | grep -vE '/(libc|libm|libpthread|libdl|librt|ld-linux[^/]*)\.so' \
       | xargs -r -I{} cp -L {} /out/lib/

FROM ubuntu:24.04 AS runtime
RUN groupadd --system --gid 10001 dfs \
    && useradd --system --uid 10001 --gid dfs --no-create-home --shell /usr/sbin/nologin dfs \
    && mkdir -p /data /etc/dfs \
    && chown dfs:dfs /data
COPY --from=builder /out/lib/ /opt/dfs/lib/
COPY --from=builder /out/bin/ /usr/local/bin/
COPY config/cluster.container.json /etc/dfs/cluster.json

ENV LD_LIBRARY_PATH=/opt/dfs/lib \
    DFS_CONFIG=/etc/dfs/cluster.json \
    DFS_DATA_DIR=/data \
    DFS_LISTEN=0.0.0.0:50051

USER dfs
VOLUME ["/data"]
EXPOSE 50051
ENTRYPOINT ["file-server"]
