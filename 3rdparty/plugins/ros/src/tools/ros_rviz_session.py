"""Own an RViz session and, optionally, a private Nav2 map server.

Called by QProcess with each argument passed separately (no shell interpolation).
If no file was selected, RViz uses the live /map topic as before.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time
import uuid


def arguments(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", default="")
    parser.add_argument("--map-file", default="")
    parser.add_argument("--sim-time", choices=("true", "false"), default="false")
    parser.add_argument("--point-topic", default="")
    return parser.parse_args(argv)


def rviz_arguments(options, preview_topic=""):
    executable = shutil.which("rviz2")
    if not executable:
        raise RuntimeError("rviz2 executable was not found")
    command = [executable]
    if options.config:
        command += ["-d", options.config]
    command += ["--ros-args", "-p", "use_sim_time:=" + options.sim_time]
    if preview_topic:
        command += ["-r", "/map:=" + preview_topic]
    if options.point_topic:
        command += ["-r", "/clicked_point:=" + options.point_topic]
    return command


class Session:
    def __init__(self):
        self.stopping = False
        self.children = []

    def request_stop(self, *_):
        self.stopping = True

    def start(self, command):
        if self.stopping:
            raise InterruptedError()
        # Launch the actual executable rather than ros2 run; its PID belongs
        # to this session and can be reaped directly.
        child = subprocess.Popen(command)
        self.children.append(child)
        return child

    def check(self, child):
        if self.stopping:
            raise InterruptedError()
        if child.poll() is not None:
            raise RuntimeError(f"Map server exited unexpectedly ({child.returncode})")

    def close(self):
        # Signal both children before waiting, then bound the total teardown
        # time so the owning QProcess can shut down cleanly.
        for child in reversed(self.children):
            if child.poll() is None:
                try:
                    child.send_signal(signal.SIGINT)
                except ProcessLookupError:
                    pass
        deadline = time.monotonic() + 0.75
        for child in reversed(self.children):
            try:
                child.wait(timeout=max(0.0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                child.kill()
        for child in self.children:
            child.wait()


def activate_map(session, server, namespace):
    import rclpy
    from lifecycle_msgs.msg import Transition
    from lifecycle_msgs.srv import ChangeState
    from rclpy.signals import SignalHandlerOptions

    # The session owns SIGINT/SIGTERM handling and must clean up both children.
    rclpy.init(args=[], signal_handler_options=SignalHandlerOptions.NO)
    node = None
    try:
        node = rclpy.create_node("controller", namespace=namespace)
        service = node.create_client(ChangeState, namespace + "/map_server/change_state")
        deadline = time.monotonic() + 20.0

        while not service.wait_for_service(timeout_sec=0.1):
            session.check(server)
            if time.monotonic() >= deadline:
                raise RuntimeError("Timed out waiting for the preview map server")

        for transition in (Transition.TRANSITION_CONFIGURE, Transition.TRANSITION_ACTIVATE):
            session.check(server)
            request = ChangeState.Request()
            request.transition.id = transition
            future = service.call_async(request)
            deadline = time.monotonic() + 20.0
            while not future.done():
                session.check(server)
                if time.monotonic() >= deadline:
                    raise RuntimeError("Timed out configuring/activating the preview map")
                rclpy.spin_once(node, timeout_sec=0.1)
            response = future.result()
            if response is None or not response.success:
                raise RuntimeError("Nav2 could not configure/activate the map; check the YAML and image")
    finally:
        if node is not None:
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


def run(options):
    if not options.map_file:
        # Without a configured map there is no additional ROS node to manage.
        # exec keeps the normal RViz process ownership and behavior.
        command = rviz_arguments(options)
        os.execv(command[0], command)

    # Resolve relative image filenames against the YAML's own directory:
    # Nav2's map loader handles this and all map metadata, not our Qt code.
    map_file = Path(options.map_file).absolute()
    if not map_file.is_file():
        raise RuntimeError(f"Map YAML does not exist: {map_file}")

    from ament_index_python.packages import get_package_prefix

    server_path = Path(get_package_prefix("nav2_map_server")) / "lib/nav2_map_server/map_server"
    if not server_path.is_file():
        raise RuntimeError(f"Nav2 map server executable not found: {server_path}")

    session = Session()
    signal.signal(signal.SIGINT, session.request_stop)
    signal.signal(signal.SIGTERM, session.request_stop)
    namespace = "/maki_preview_" + uuid.uuid4().hex
    preview_topic = namespace + "/map"

    try:
        # Isolate all map services and the transient-local map publication.
        # A running robot can continue using its own /map unchanged.
        command = [
            str(server_path), "--ros-args",
            "-r", "__ns:=" + namespace,
            "-p", "yaml_filename:=" + json.dumps(str(map_file)),
            "-p", "topic_name:=" + preview_topic,
            "-p", "frame_id:=map",
            "-p", "use_sim_time:=false",
        ]
        server = session.start(command)
        activate_map(session, server, namespace)
        session.check(server)
        rviz = session.start(rviz_arguments(options, preview_topic))
        while rviz.poll() is None and not session.stopping:
            session.check(server)
            time.sleep(0.1)
        return 0 if session.stopping else rviz.returncode
    except InterruptedError:
        return 0
    finally:
        session.close()


if __name__ == "__main__":
    try:
        sys.exit(run(arguments(sys.argv[1:])))
    except Exception as error:
        print(f"RViz session: {error}", file=sys.stderr, flush=True)
        sys.exit(1)
