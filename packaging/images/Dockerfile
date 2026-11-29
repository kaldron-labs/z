FROM ubuntu@sha256:c098726dd9b9733f3e885f8de0ef375206a311b0a317eadc40d347b1115fb944 AS base

ARG Z_VERSION
LABEL org.opencontainers.image.title="Z contributor toolchain" org.opencontainers.image.version="${Z_VERSION}"

COPY zframework.tar.xz /tmp/zframework.tar.xz
COPY pcre/*.deb /tmp/z-pcre/
RUN apt-get update && apt-get install -y --no-install-recommends \
      binutils-dev ca-certificates cmake g++ gcc git libc-ares-dev libc6-dev \
      libck-dev libhwloc-dev libiberty-dev libssl-dev linux-libc-dev \
      ninja-build pkgconf xz-utils \
    && dpkg -i /tmp/z-pcre/*.deb \
    && mkdir -p /opt/z/source /usr/share/zframework \
    && tar -xf /tmp/zframework.tar.xz -C /opt/z/source --strip-components=1 \
    && test "$(cat /opt/z/source/VERSION)" = "$Z_VERSION" \
    && /opt/z/source/scripts/setup-deps '-DZ_COMPONENTS=foundation;rest;fix;pkt_afp' \
    && dpkg-query -W -f='${binary:Package}\t${Version}\n' > /usr/share/zframework/packages.tsv \
    && rm -rf /tmp/z-pcre /tmp/zframework.tar.xz /var/lib/apt/lists/*

WORKDIR /opt/z/source

FROM base AS fixtures

ENV GOMODCACHE=/opt/z/go-mod GOTOOLCHAIN=local
RUN apt-get update && apt-get install -y --no-install-recommends \
      ethtool golang-go iproute2 nodejs npm openssl python3 tcpdump time \
    && cd /opt/z/source/zrest/interop/go && go mod download && go mod verify \
    && chmod -R a+rX /opt/z/go-mod \
    && ZPROVE_CACHE=/opt/z/zprove node /opt/z/source/scripts/setup-zprove.mjs \
    && chmod -R a+rX /opt/z/zprove \
    && ZPROVE_CACHE=/opt/z/zprove /opt/z/source/scripts/setup-deps '-DZ_COMPONENTS=foundation;rest;fix;packet;utcp' \
      -DZ_TEST_MODULES=zu -DZ_INTEGRATION_MODULES=zrest \
      -DZ_INTEROP_MODULES=zrest -DZ_BENCHMARK_MODULES=zfix \
    && dpkg-query -W -f='${binary:Package}\t${Version}\n' > /usr/share/zframework/packages.tsv \
    && rm -rf /var/lib/apt/lists/*
ENV GOPROXY=off ZPROVE_CACHE=/opt/z/zprove
