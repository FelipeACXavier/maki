# This should work under wayland and x11
HOST_SOCKET="$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
ROS_DISTRO="humble"
USER="$(id -un)"

while [[ $# -gt 0 ]]; do
  key="$1"
  case $key in
      --ros)
      ROS_DISTRO="$2"
      shift
      shift
      ;;
      --user)
      USER="$2"
      shift
      shift
      ;;
  esac
done

xhost +SI:localuser:$(id -un)
docker run -it --rm \
  --name maki \
  --user "$(id -u):$(id -g)" \
  --net=host \
  --device /dev/dri \
  -e QT_QPA_PLATFORM=wayland \
  -e WAYLAND_DISPLAY=/tmp/maki-wayland.sock \
  -e XDG_RUNTIME_DIR=/tmp/maki-runtime \
  -e DISPLAY="$DISPLAY" \
  --tmpfs "/tmp/maki-runtime:rw,uid=$(id -u),gid=$(id -g),mode=0700" \
  --mount "type=bind,source=$HOST_SOCKET,target=/tmp/maki-wayland.sock" \
  -v /tmp/.X11-unix:/tmp/.X11-unix:ro \
  -v "$PWD:/home/$USER/maki:rw" \
  -v "$HOME/ros2_ws:/home/$USER/ros2_ws:rw" \
  maki-$ROS_DISTRO:v1.0.0
