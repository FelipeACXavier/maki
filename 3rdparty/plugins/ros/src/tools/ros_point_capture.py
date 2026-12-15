"""Stream clicked map points from RViz as newline-delimited JSON."""
import json
import math
import sys
import uuid

import rclpy
from geometry_msgs.msg import PointStamped
from rclpy.executors import ExternalShutdownException
from rclpy.qos import QoSProfile, ReliabilityPolicy, DurabilityPolicy


def send(event):
    print(json.dumps(event, allow_nan=False, separators=(",", ":")), flush=True)


def on_point(message):
    x, y, z = message.point.x, message.point.y, message.point.z
    if all(math.isfinite(v) for v in (x, y, z)):
        send({"event": "point", "frame": message.header.frame_id,
              "x": x, "y": y, "z": z})


def main(topic):
    rclpy.init(args=[])
    node = None
    try:
        node = rclpy.create_node(
            "maki_point_capture_" + uuid.uuid4().hex,
            start_parameter_services=False,
            enable_rosout=False,
        )
        qos = QoSProfile(depth=100, reliability=ReliabilityPolicy.RELIABLE,
                         durability=DurabilityPolicy.VOLATILE)
        subscription = node.create_subscription(PointStamped, topic, on_point, qos)
        send({"event": "ready"})
        rclpy.spin(node)
    except (KeyboardInterrupt, ExternalShutdownException):
        pass
    finally:
        if node is not None:
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == "__main__":
    main(sys.argv[1])
