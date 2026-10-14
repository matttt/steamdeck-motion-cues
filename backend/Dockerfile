# Build against an older glibc than SteamOS, so the bundle also runs on older Decks.
FROM ubuntu:22.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake libglfw3-dev libgl1-mesa-dev libglu1-mesa-dev \
    libx11-dev libxcursor-dev libxrandr-dev libxi-dev libxinerama-dev \
    libxxf86vm-dev patchelf python3 \
    && rm -rf /var/lib/apt/lists/*
COPY . /source/backend
RUN /source/backend/build.sh

FROM scratch AS artifacts
COPY --from=build /source/bin /bin
