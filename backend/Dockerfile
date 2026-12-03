# Build against an older glibc than SteamOS, so the bundle also runs on older Decks.
FROM ubuntu:22.04 AS toolchain
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake libglfw3-dev libgl1-mesa-dev libglu1-mesa-dev \
    libx11-dev libxcursor-dev libxrandr-dev libxi-dev libxinerama-dev \
    libxxf86vm-dev patchelf python3 \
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
