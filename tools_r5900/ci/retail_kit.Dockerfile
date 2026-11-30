# Compiler/runtime dependencies only: no llvm-22-dev, CMake or converter build.
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl \
    && install -d -m 0755 /etc/apt/keyrings \
    && curl --fail --silent --show-error --location https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/keyrings/llvm-archive.asc \
    && echo 'deb [signed-by=/etc/apt/keyrings/llvm-archive.asc] https://apt.llvm.org/noble/ llvm-toolchain-noble-22 main' > /etc/apt/sources.list.d/llvm-22.list \
    && apt-get update \
    && apt-get install -y --no-install-recommends clang-22 lld-22 build-essential python3-venv time binutils libzstd1 zlib1g libtinfo6 \
    && rm -rf /var/lib/apt/lists/*
RUN if dpkg-query -W -f='${db:Status-Status}' llvm-22-dev 2>/dev/null | grep -qx installed; then exit 1; fi
WORKDIR /work
