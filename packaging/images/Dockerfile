ARG UBUNTU_IMAGE=ubuntu@sha256:c098726dd9b9733f3e885f8de0ef375206a311b0a317eadc40d347b1115fb944

FROM ${UBUNTU_IMAGE} AS installer-bootstrap
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl sudo xz-utils \
    && printf '%s\n' 'Defaults:ubuntu logfile=/var/log/z-bootstrap-sudo' \
        'ubuntu ALL=(root) NOPASSWD: SETENV: /usr/bin/apt-get' > /etc/sudoers.d/z-bootstrap \
    && chmod 0440 /etc/sudoers.d/z-bootstrap \
    && visudo -cf /etc/sudoers.d/z-bootstrap \
    && rm -rf /var/lib/apt/lists/*

FROM ${UBUNTU_IMAGE} AS pcre-builder
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates cmake curl dpkg-dev file g++ gcc libc6-dev make xz-utils \
    && rm -rf /var/lib/apt/lists/*

FROM ${UBUNTU_IMAGE} AS base

ARG Z_VERSION
LABEL org.opencontainers.image.title="Z contributor toolchain" org.opencontainers.image.version="${Z_VERSION}"

COPY zof.tar.xz /tmp/zof.tar.xz
COPY pcre/*.deb /tmp/z-pcre/
RUN apt-get update && apt-get install -y --no-install-recommends \
      binutils-dev ca-certificates cmake g++ gcc git libc-ares-dev libc6-dev \
      libck-dev libhwloc-dev libiberty-dev libssl-dev libzstd-dev linux-libc-dev make \
      ninja-build pkgconf python3 xz-utils \
    && dpkg -i /tmp/z-pcre/*.deb \
    && mkdir -p /opt/z/source /usr/share/zof \
    && tar -xf /tmp/zof.tar.xz -C /opt/z/source --strip-components=1 \
    && test "$(cat /opt/z/source/VERSION)" = "$Z_VERSION" \
    && sha256sum /tmp/zof.tar.xz | cut -d ' ' -f 1 > /usr/share/zof/source.sha256 \
    && /opt/z/source/scripts/setup-deps --compiler gcc '-DZ_COMPONENTS=foundation;rest;fix;pkt_afp' \
    && dpkg-query -W -f='${binary:Package}\t${Version}\n' > /usr/share/zof/packages.tsv \
    && rm -rf /tmp/z-pcre /tmp/zof.tar.xz /var/lib/apt/lists/*

WORKDIR /opt/z/source

FROM base AS debian-packager
RUN apt-get update && apt-get install -y --no-install-recommends dpkg-dev file \
    && rm -rf /var/lib/apt/lists/*

FROM base AS http-sanitizers
ENV ZPROVE_CACHE=/opt/z/zprove
RUN apt-get update && apt-get install -y --no-install-recommends clang libclang-rt-dev nodejs npm valgrind \
    && /opt/z/source/scripts/install-zprove \
    && chmod -R a+rX /opt/z/zprove \
    && install -d -m 1777 /opt/z/source/build \
    && rm -rf /var/lib/apt/lists/*

FROM base AS fix-interop
ENV ZPROVE_CACHE=/opt/z/zprove
RUN apt-get update && apt-get install -y --no-install-recommends curl nodejs npm openssl patch \
    && /opt/z/source/scripts/install-zprove \
    && sh /opt/z/source/zfix/interop/build-quickfix.sh --fetch /opt/z/quickfix \
    && chmod -R a+rX /opt/z/zprove /opt/z/quickfix \
    && rm -rf /var/lib/apt/lists/*

FROM base AS optional-sdk
ENV ZPROVE_CACHE=/opt/z/zprove
RUN apt-get update && apt-get install -y --no-install-recommends \
      libgtk-3-dev libpq-dev libsqlite3-dev make nodejs npm postgresql \
      postgresql-server-dev-all sqlite3 xauth xvfb \
    && /opt/z/source/scripts/install-zprove \
    && chmod -R a+rX /opt/z/zprove \
    && useradd --create-home --shell /bin/sh zverify \
    && rm -rf /var/lib/apt/lists/*
USER zverify

FROM base AS fixtures

ENV GOMODCACHE=/opt/z/go-mod GOTOOLCHAIN=local
RUN apt-get update && apt-get install -y --no-install-recommends \
      caddy curl dbus-daemon ethtool gnome-keyring golang-go iproute2 libdbus-1-dev libglib2.0-bin \
      nghttp2-client nghttp2-server nodejs npm openssl protobuf-compiler tcpdump time \
    && cd /opt/z/source/zrest/interop/go && go mod download && go mod verify \
    && cd /opt/z/source/zgrpc/interop/go && go mod download && go mod verify \
    && GOBIN=/usr/local/bin go install -p 1 google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.12 \
    && GOBIN=/usr/local/bin go install -p 1 google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2 \
    && chmod -R a+rX /opt/z/go-mod \
    && ZPROVE_CACHE=/opt/z/zprove /opt/z/source/scripts/install-zprove \
    && npm --prefix /opt/z/source/scripts/toml ci --ignore-scripts \
    && chmod -R a+rX /opt/z/zprove \
    && ZPROVE_CACHE=/opt/z/zprove /opt/z/source/scripts/setup-deps --compiler gcc '-DZ_COMPONENTS=foundation;rest;fix;packet;utcp' \
      -DZ_TEST_MODULES=zu '-DZ_INTEGRATION_MODULES=zdbus;ztls;zhttp;zrest' \
      '-DZ_INTEROP_MODULES=zdbus;ztls;zhttp;zrest;zgrpc' -DZ_BENCHMARK_MODULES=zfix \
    && dpkg-query -W -f='${binary:Package}\t${Version}\n' > /usr/share/zof/packages.tsv \
    && rm -rf /var/lib/apt/lists/*
ENV GOPROXY=off ZPROVE_CACHE=/opt/z/zprove
