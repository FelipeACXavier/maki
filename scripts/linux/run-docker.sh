#!/usr/bin/env bash

ROS_DISTRO="humble"
USER="$(id -un)"
ENABLE_AUDIO=true

HOST_UID="$(id -u)"
HOST_GID="$(id -g)"
HOST_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$HOST_UID}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --ros)
      ROS_DISTRO="$2"
      shift 2
      ;;
    --user)
      USER="$2"
      shift 2
      ;;
    --no-audio)
      ENABLE_AUDIO=false
      shift
      ;;
    *)
      echo "Unknown argument: $1"
      exit 1
      ;;
  esac
done

DOCKER_ARGS=()

# Wayland support
if [[ -n "${WAYLAND_DISPLAY:-}" ]] && \
   [[ -S "$HOST_RUNTIME_DIR/$WAYLAND_DISPLAY" ]]; then

  echo "Wayland detected"
  DOCKER_ARGS+=(
    -e QT_QPA_PLATFORM=wayland
    -e WAYLAND_DISPLAY=/tmp/maki-wayland.sock
    --mount "type=bind,source=$HOST_RUNTIME_DIR/$WAYLAND_DISPLAY,target=/tmp/maki-wayland.sock"
  )
else
  echo "Using X11"
  DOCKER_ARGS+=(-e QT_QPA_PLATFORM=xcb)
fi

# X11 / XWayland support
if [[ -n "${DISPLAY:-}" ]] && [[ -d /tmp/.X11-unix ]]; then
  xhost "+SI:localuser:$(id -un)"
  DOCKER_ARGS+=(
    -e "DISPLAY=$DISPLAY"
    -v /tmp/.X11-unix:/tmp/.X11-unix:ro
  )
fi

# PulseAudio / PipeWire support
if [[ "$ENABLE_AUDIO" == true ]] && \
   [[ -S "$HOST_RUNTIME_DIR/pulse/native" ]]; then

  echo "Audio support enabled"
  DOCKER_ARGS+=(
    -e PULSE_SERVER=unix:/tmp/pulse/native
    -e SDL_AUDIODRIVER=pulseaudio
    -v "$HOST_RUNTIME_DIR/pulse:/tmp/pulse:ro"
  )
else
  echo "Audio support disabled"
fi

# GPU acceleration
if [[ -d /dev/dri ]]; then
  DOCKER_ARGS+=(--device /dev/dri)
fi

docker run -it --rm \
  --name maki \
  --user "$HOST_UID:$HOST_GID" \
  --net=host \
  -e XDG_RUNTIME_DIR=/tmp/maki-runtime \
  --tmpfs "/tmp/maki-runtime:rw,uid=$HOST_UID,gid=$HOST_GID,mode=0700" \
  -v "$PWD:/home/$USER/maki:rw" \
  -v "$HOME/ros2_ws:/home/$USER/ros2_ws:rw" \
  "${DOCKER_ARGS[@]}" \
  "maki-$ROS_DISTRO:v1.0.0"

# To remember
# ./scripts/linux/build.sh --docker --ros humble --no-tests
# ASAN_OPTIONS=detect_leaks=0 ./build/docker/debug/app/maki 2>&1 | grep --line-buffered -v "Sensor origin" | grep --line-buffered -v rviz | grep --line-buffered -v "frame does not exist"
