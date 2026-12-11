"""One-shot JSON bridge for the MAKI ROS parameter tool (ROS 2 Humble+).

Only the standard ROS parameter services are used. Values travel as JSON text
so signed 64-bit integers are not rounded by Qt's JSON number conversion.
"""

import json
import math
import sys
import time
import uuid

TYPE_FIELDS = {
    1: "bool_value", 2: "integer_value", 3: "double_value", 4: "string_value",
    5: "byte_array_value", 6: "bool_array_value", 7: "integer_array_value",
    8: "double_array_value", 9: "string_array_value",
}
TYPE_NAMES = {
    0: "Not set", 1: "Boolean", 2: "Integer", 3: "Double", 4: "String",
    5: "Byte array", 6: "Boolean array", 7: "Integer array",
    8: "Double array", 9: "String array",
}


def _check_scalar(value, kind):
    if kind == 1:
        if type(value) is not bool:
            raise ValueError("Expected true or false")
        return value
    if kind == 2:
        if type(value) is not int or not -(2**63) <= value < 2**63:
            raise ValueError("Expected a signed 64-bit integer")
        return value
    if kind == 3:
        # JSON numbers only. Finite values avoid silent overflow and NaN.
        if type(value) not in (int, float):
            raise ValueError("Expected a number")
        try:
            result = float(value)
        except OverflowError as error:
            raise ValueError("Double is outside the supported range") from error
        if not math.isfinite(result):
            raise ValueError("Expected a finite double")
        return result
    if kind == 4:
        if type(value) is not str:
            raise ValueError('Expected a JSON string, e.g. "map"')
        return value
    raise ValueError("Unsupported scalar type")


def parse_value(text, kind):
    value = json.loads(text)
    if 1 <= kind <= 4:
        return _check_scalar(value, kind)
    if kind not in range(5, 10):
        raise ValueError("Parameter type is not set or is unsupported")
    if type(value) is not list:
        raise ValueError("Expected a JSON array, e.g. [1, 2, 3]")
    if kind == 5:
        if any(type(item) is not int or not 0 <= item <= 255 for item in value):
            raise ValueError("Byte array values must be integers from 0 to 255")
        # rcl_interfaces/msg/ParameterValue uses byte[], not uint8[].
        return [bytes([item]) for item in value]
    return [_check_scalar(item, kind - 5) for item in value]


def value_text(value):
    kind = int(value.type)
    if kind not in TYPE_FIELDS:
        return "null"
    data = getattr(value, TYPE_FIELDS[kind])
    if kind >= 5:
        data = list(data)
        if kind == 5:
            data = [item[0] if isinstance(item, (bytes, bytearray)) else item for item in data]
    # ROS may expose non-finite doubles. Render them, but require finite edits.
    return json.dumps(data, ensure_ascii=False)


def descriptor_data(descriptor):
    if descriptor is None:
        return {"readOnly": True, "description": "Parameter descriptor unavailable; editing disabled."}
    constraints = [descriptor.additional_constraints] if descriptor.additional_constraints else []
    for item in descriptor.integer_range:
        constraints.append(f"Integer range: {item.from_value} to {item.to_value}, step {item.step}")
    for item in descriptor.floating_point_range:
        constraints.append(f"Double range: {item.from_value} to {item.to_value}, step {item.step}")
    return {
        "readOnly": bool(descriptor.read_only),
        "description": descriptor.description,
        "constraints": "\n".join(constraints),
        "dynamicTyping": bool(descriptor.dynamic_typing),
        "declaredType": int(descriptor.type),
    }


def call_many(node, calls, timeout=5.0):
    """Issue independent service requests concurrently with one shared deadline."""
    import rclpy

    clients = []
    results = {}
    pending = {}
    try:
        for key, service_type, name, request in calls:
            try:
                client = node.create_client(service_type, name)
                clients.append(client)
                pending[key] = (client, request, None)
            except Exception as error:
                results[key] = (None, str(error))
        deadline = time.monotonic() + timeout
        while pending and time.monotonic() < deadline:
            for key, (client, request, future) in list(pending.items()):
                try:
                    if future is None and client.service_is_ready():
                        future = client.call_async(request)
                        pending[key] = (client, request, future)
                    if future is not None and future.done():
                        results[key] = (future.result(), "")
                        del pending[key]
                except Exception as error:
                    results[key] = (None, str(error))
                    del pending[key]
            if pending:
                rclpy.spin_once(node, timeout_sec=min(0.1, max(0.0, deadline - time.monotonic())))
        for key, (_, _, future) in pending.items():
            results[key] = (None, "Service response timed out" if future is not None else "Service unavailable")
        return results
    finally:
        for client in clients:
            node.destroy_client(client)


def graph(node, discovery_time=1.5):
    import rclpy

    deadline = time.monotonic() + discovery_time
    while time.monotonic() < deadline:
        rclpy.spin_once(node, timeout_sec=min(0.1, max(0.0, deadline - time.monotonic())))
    return dict(node.get_service_names_and_types())


def graph_entries(names_and_types):
    return [{"name": name, "types": sorted(set(types))}
            for name, types in sorted(names_and_types)]


def inspect_graph(node):
    """A snapshot of actual DDS graph endpoints, including hidden interfaces."""
    services = graph(node)  # Let the new DDS participant discover its peers.
    topics = node.get_topic_names_and_types()
    nodes = []
    queries = (("publishers", node.get_publisher_names_and_types_by_node),
               ("subscribers", node.get_subscriber_names_and_types_by_node),
               ("servers", node.get_service_names_and_types_by_node),
               ("clients", node.get_client_names_and_types_by_node))
    for name, namespace in sorted(set(node.get_node_names_and_namespaces())):
        full_name = namespace.rstrip("/") + "/" + name
        entry = {"name": full_name, "error": ""}
        errors = []
        for field, query in queries:
            try:
                entry[field] = graph_entries(query(name, namespace))
            except Exception as error:
                entry[field] = []
                errors.append(f"{field}: {error}")
        entry["error"] = "\n".join(errors)
        nodes.append(entry)
    return {"ok": True, "nodes": nodes, "topics": graph_entries(topics),
            "services": graph_entries(services.items())}


def list_parameters(node):
    from rcl_interfaces.srv import DescribeParameters, GetParameters, ListParameters

    services = graph(node)
    suffix = "/list_parameters"
    names = sorted(name[:-len(suffix)] for name, types in services.items()
                   if name.endswith(suffix) and "rcl_interfaces/srv/ListParameters" in types)
    calls = [(name, ListParameters, name + suffix, ListParameters.Request(depth=0)) for name in names]
    listed = call_many(node, calls)
    rows = {name: {"name": name, "parameters": [], "error": ""} for name in names}
    requests = []
    param_names = {}
    for name in names:
        response, error = listed[name]
        if response is None:
            rows[name]["error"] = error
            continue
        parameters = sorted(response.result.names)
        param_names[name] = parameters
        if parameters:
            requests.extend([
                ((name, "get"), GetParameters, name + "/get_parameters", GetParameters.Request(names=parameters)),
                ((name, "describe"), DescribeParameters, name + "/describe_parameters", DescribeParameters.Request(names=parameters)),
            ])
    details = call_many(node, requests)
    for name, parameters in param_names.items():
        if not parameters:
            continue
        values, error = details[(name, "get")]
        descriptors, desc_error = details[(name, "describe")]
        if values is None or len(values.values) != len(parameters):
            rows[name]["error"] = error or "Unexpected response length from get_parameters"
            continue
        if descriptors is None or len(descriptors.descriptors) != len(parameters):
            rows[name]["error"] = desc_error or "Unexpected response length from describe_parameters"
            descriptors = None
        for index, parameter in enumerate(parameters):
            value = values.values[index]
            descriptor = descriptors.descriptors[index] if descriptors is not None else None
            meta = descriptor_data(descriptor)
            kind = int(value.type)
            edit_kind = kind or meta.get("declaredType", 0)
            editable = edit_kind in TYPE_FIELDS and not meta["readOnly"]
            rows[name]["parameters"].append({
                "name": parameter, "type": TYPE_NAMES.get(kind, "Unknown"),
                "typeId": edit_kind, "editType": TYPE_NAMES.get(edit_kind, "Unknown"),
                "value": value_text(value), "editable": editable, **meta,
            })
    return {"ok": True, "nodes": list(rows.values())}


def set_parameter(node, request):
    from rcl_interfaces.msg import Parameter, ParameterValue
    from rcl_interfaces.srv import DescribeParameters, GetParameters, SetParametersAtomically

    node_name = request["node"]
    name = request["name"]
    kind = int(request["typeId"])
    parsed = parse_value(request["value"], kind)
    # Query the current value and metadata again before setting: the node may
    # have changed type or become read-only since the previous refresh.
    checks = call_many(node, [
        ("get", GetParameters, node_name + "/get_parameters", GetParameters.Request(names=[name])),
        ("describe", DescribeParameters, node_name + "/describe_parameters", DescribeParameters.Request(names=[name])),
    ])
    values, error = checks["get"]
    descriptors, desc_error = checks["describe"]
    if values is None or len(values.values) != 1:
        raise RuntimeError(error or "Could not read the current parameter")
    if descriptors is None or len(descriptors.descriptors) != 1:
        raise RuntimeError(desc_error or "Could not read the parameter descriptor")
    descriptor = descriptors.descriptors[0]
    current_kind = int(values.values[0].type) or int(descriptor.type)
    if descriptor.read_only:
        raise ValueError("This parameter is read-only")
    if current_kind != kind:
        raise ValueError("Parameter type changed; refresh the list before editing")
    # Reject stale edits rather than silently overwrite an intervening change.
    if value_text(values.values[0]) != request["previous"]:
        raise ValueError("Parameter value changed; refresh before editing")
    value = ParameterValue(type=kind)
    setattr(value, TYPE_FIELDS[kind], parsed)
    parameter = Parameter(name=name, value=value)
    result, error = call_many(node, [
        ("set", SetParametersAtomically, node_name + "/set_parameters_atomically",
         SetParametersAtomically.Request(parameters=[parameter])),
    ])["set"]
    if result is None:
        raise RuntimeError(f"Set result unavailable ({error}); refresh to verify the current value")
    if not result.result.successful:
        raise ValueError(result.result.reason or "The ROS node rejected the value")
    return {"ok": True}


def main():
    import rclpy

    request = json.load(sys.stdin)
    rclpy.init(args=[])
    node = None
    try:
        node = rclpy.create_node(("maki_graph_tool_" if request.get("operation") == "graph" else "maki_parameter_tool_") + uuid.uuid4().hex[:12],
                                 start_parameter_services=False, enable_rosout=False)
        operation = request.get("operation")
        if operation == "list":
            return list_parameters(node)
        if operation == "set":
            return set_parameter(node, request)
        if operation == "graph":
            return inspect_graph(node)
        raise ValueError("Unknown operation")
    finally:
        if node is not None:
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == "__main__":
    try:
        response = main()
    except Exception as error:
        response = {"ok": False, "error": str(error)}
    # Keep a marker so incidental output from ROS/shell initialization cannot
    # be mistaken for the protocol response.
    print("MAKI_ROS_RESPONSE:" + json.dumps(response, ensure_ascii=True), flush=True)
