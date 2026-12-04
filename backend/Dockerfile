# Build against Ubuntu 22.04's glibc and libstdc++ for compatibility with SteamOS.
FROM ubuntu:22.04@sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb AS toolchain
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential ca-certificates cmake libglvnd-dev libwayland-dev pkg-config \
    libx11-dev libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev \
    && rm -rf /var/lib/apt/lists/*
ENV BUILD_DIR=/tmp/build

# Local build: docker build --target artifacts --output type=local,dest=. backend
FROM toolchain AS build
COPY . /source/backend
RUN /source/backend/build.sh /source/bin

FROM scratch AS artifacts
COPY --from=build /source/bin /bin

# Default target, used by the Decky CLI and the plugin store CI: they run this image
# with the backend source mounted at /backend and the plugin's bin/ at /backend/out.
FROM toolchain AS decky
ENTRYPOINT ["/backend/build.sh", "/backend/out"]
