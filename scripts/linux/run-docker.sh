#!/usr/bin/env bash

ROS_DISTRO="humble"
USER="$(id -un)"
ENABLE_AUDIO=true
BUILD_MAKI=false
RUN_MAKI=false

HOST_UID="$(id -u)"
HOST_GID="$(id -g)"
HOST_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$HOST_UID}"

# Persistent configuration
MAKI_CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/Savant"
mkdir -p "$MAKI_CONFIG_DIR"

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
    --build)
      BUILD_MAKI=true
      shift
      ;;
    --run)
      RUN_MAKI=true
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

# Desktop integration
# Host browser integration
if command -v xdg-open >/dev/null 2>&1; then
  echo "Host browser integration enabled"

  BROWSER_BRIDGE_DIR="$(mktemp -d)"
  BROWSER_BRIDGE_FIFO="$BROWSER_BRIDGE_DIR/open-url"

  mkfifo -m 600 "$BROWSER_BRIDGE_FIFO"

  (
    exec 3<>"$BROWSER_BRIDGE_FIFO"

    while IFS= read -r url <&3; do
      # Only accept Verum activation URLs.
      if [[ "$url" =~ ^https://verum\.com/api/account/login/\?code=[A-Za-z0-9-]+$ ]]; then
        xdg-open "$url" 3>&- </dev/null >/dev/null 2>&1 &
      fi
    done
  ) &

  BROWSER_BRIDGE_PID=$!

  cleanup_browser_bridge() {
    kill "$BROWSER_BRIDGE_PID" 2>/dev/null || true
    wait "$BROWSER_BRIDGE_PID" 2>/dev/null || true
    rm -f "$BROWSER_BRIDGE_FIFO"
    rmdir "$BROWSER_BRIDGE_DIR"
  }

  trap cleanup_browser_bridge EXIT

  DOCKER_ARGS+=(
    -e BROWSER=/usr/local/bin/maki-host-browser
    --mount "type=bind,source=$BROWSER_BRIDGE_DIR,target=/tmp/maki-browser"
  )
fi

# GPU acceleration
if [[ -d /dev/dri ]]; then
  DOCKER_ARGS+=(--device /dev/dri)
fi

# Persistent application settings
DOCKER_ARGS+=(
  -e "XDG_CONFIG_HOME=/home/$USER/.config"
  -v "$MAKI_CONFIG_DIR:/home/$USER/.config/Savant:rw"
)

# Startup command
START_COMMAND=(bash -i)

if [[ "$BUILD_MAKI" == true || "$RUN_MAKI" == true ]]; then
  START_COMMAND=(bash -ic '
    ROS_DISTRO="$1"
    BUILD_MAKI="$2"
    RUN_MAKI="$3"

    MAKI_EXECUTABLE="./build/docker/debug/app/maki"

    if [[ "$BUILD_MAKI" == true ]]; then
      echo "Building MAKI..."

      ./scripts/linux/build.sh \
        --docker \
        --ros "$ROS_DISTRO" \
        --verbose \
        --no-tests || exit $?
    fi

    if [[ "$RUN_MAKI" == true ]]; then
      export ASAN_OPTIONS=detect_leaks=0

      if [[ -x "$MAKI_EXECUTABLE" ]]; then
        echo "Starting MAKI..."
        exec "$MAKI_EXECUTABLE"
      elif command -v maki >/dev/null 2>&1; then
        exec maki
      else
        echo "MAKI executable not found. Try using --build first."
        exec bash -i
      fi
    fi

    exec bash -i
  ' maki-start "$ROS_DISTRO" "$BUILD_MAKI" "$RUN_MAKI")
fi

# Start container
docker run -it --rm \
  --name maki \
  --user "$HOST_UID:$HOST_GID" \
  --net=host \
  --workdir "/home/$USER/maki" \
  -e XDG_RUNTIME_DIR=/tmp/maki-runtime \
  --tmpfs "/tmp/maki-runtime:rw,uid=$HOST_UID,gid=$HOST_GID,mode=0700" \
  -v "$PWD:/home/$USER/maki:rw" \
  -v "$HOME/ros2_ws:/home/$USER/ros2_ws:rw" \
  "${DOCKER_ARGS[@]}" \
  "maki-$ROS_DISTRO:v1.0.0" \
  "${START_COMMAND[@]}"
