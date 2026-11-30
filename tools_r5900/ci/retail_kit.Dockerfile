# Compiler/runtime dependencies only: no llvm-22-dev, CMake or converter build.
FROM ubuntu:24.04@sha256:562111b88caa79c71391c0c4d3c2114a7d5c35915c20561fd893cb1e07929e6b
# Use the hosted runner's trust bundle only for initial HTTPS provisioning.
# APT still verifies the Ubuntu archive signatures; TLS verification stays enabled.
RUN --mount=type=secret,id=bootstrap_ca,required=true,mode=0444 \
    printf '%s\n' 'Acquire::Retries "3";' 'Acquire::http::Timeout "20";' 'Acquire::https::Timeout "20";' 'APT::Update::Error-Mode "any";' > /etc/apt/apt.conf.d/99foundation-network \
    && sed -i 's|http://archive.ubuntu.com/ubuntu|https://archive.ubuntu.com/ubuntu|g; s|http://security.ubuntu.com/ubuntu|https://security.ubuntu.com/ubuntu|g' /etc/apt/sources.list.d/ubuntu.sources \
    && apt-get -o Acquire::https::CaInfo=/run/secrets/bootstrap_ca update \
    && apt-get -o Acquire::https::CaInfo=/run/secrets/bootstrap_ca install -y --no-install-recommends ca-certificates curl \
    && install -d -m 0755 /etc/apt/keyrings \
    && curl --fail --silent --show-error --location --retry 3 --connect-timeout 20 --max-time 60 https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/keyrings/llvm-archive.asc \
    && echo 'deb [signed-by=/etc/apt/keyrings/llvm-archive.asc] https://apt.llvm.org/noble/ llvm-toolchain-noble-22 main' > /etc/apt/sources.list.d/llvm-22.list \
    && apt-get update \
    && apt-get install -y --no-install-recommends clang-22 lld-22 build-essential python3-venv time binutils libzstd1 zlib1g libtinfo6 \
    && rm -rf /var/lib/apt/lists/*
RUN if dpkg-query -W -f='${db:Status-Status}' llvm-22-dev 2>/dev/null | grep -qx installed; then exit 1; fi
WORKDIR /work
