#pragma once

#include <QString>

namespace ConfigKeys
{
// Generic
static const QString MAKI = "maki";
static const QString ID = "id";
static const QString NAME = "name";
static const QString LABEL = "label";
static const QString TYPE = "type";
static const QString TYPES = "types";
static const QString CONTROL = "control";
static const QString DEFAULT = "default";
static const QString SIZE = "size";
static const QString SCALE = "scale";
static const QString NODE_ID = "nodeId";
static const QString POSITION = "position";
static const QString PARENT_ID = "parentId";
static const QString PARENT_SUB_FLOW_ID = "parentSubFlowId";
static const QString MODIFIABLE = "modifiable";
static const QString OWNER = "owner";
static const QString INFO = "info";
static const QString KIND = "kind";
static const QString VALUE = "value";
static const QString LIBRARIES = "libraries";
static const QString IS_VARIABLE = "isVariable";
static const QString EVENT = "event";
static const QString COMPONENT = "component";
static const QString TASK = "task";
static const QString COMPONENT_ID = "componentId";
static const QString COMPONENT_TYPE = "componentType";
static const QString ITEMS = "items";
static const QString FLOW = "flow";
static const QString CALL = "call";
static const QString CALL_ID = "callId";
static const QString LINKS_TO = "linksTo";

static const QString KEY = "key";
static const QString FROM = "from";
static const QString TO = "to";
static const QString VERSION = "version";

static const QString FIELDS = "fields";
static const QString EVENTS = "events";
static const QString OPTIONS = "options";
static const QString CONNECTORS = "connectors";
static const QString PROPERTIES = "properties";
static const QString CHILDREN = "children";
static const QString FLOWS = "flows";
static const QString BEHAVIOUR = "behaviour";

static const QString ARGUMENTS = "arguments";
static const QString RETURN_TYPE = "returnType";
static const QString PARAMETERS = "parameters";

static const QString BODY = "body";
static const QString X = "x";
static const QString Y = "y";
static const QString WIDTH = "width";
static const QString HEIGHT = "height";
static const QString SHAPE = "shape";
static const QString TEXT_COLOR = "textColor";
static const QString BACKGROUND_COLOR = "backgroundColor";
static const QString PIXMAP = "pixmap";
static const QString ICON = "icon";
static const QString ICON_PATH = "iconPath";
static const QString DATA = "data";
static const QString OPTION_DATA = "option_data";

static const QString SHIFT = "shift";
static const QString SOURCE = "source";
static const QString DESTINATION = "destination";
static const QString PORT = "port";
static const QString PORTS = "ports";

// Ids
static const QString CONFIG_ID = "configId";
static const QString CONNECTOR_ID = "connectorId";
static const QString ACTION_ID = "actionId";

static const QString CANVAS = "canvas";
static const QString STRUCTURAL = "structural";
static const QString BEHAVIOURAL = "behavioural";
static const QString PIPELINE = "pipeline";
static const QString VERIFICATION = "verification";
static const QString TRANSITIONS = "transitions";
static const QString NODES = "nodes";
static const QString EDGES = "edges";
static const QString CAPABILITY = "capability";

// =======================================
// Node types
static const QString KODA_NAMESPACE = "Koda::";
static const QString CAPABILITY_CALL_NODE = KODA_NAMESPACE + "Call capability";
static const QString FLOW_CALL_NODE = KODA_NAMESPACE + "Flow call";
static const QString FLOW_ABORT_NODE = KODA_NAMESPACE + "Flow abort";
static const QString WITHIN_NODE = KODA_NAMESPACE + "Within";
static const QString REPEAT_NODE = KODA_NAMESPACE + "Repeat";
static const QString RETRY_NODE = KODA_NAMESPACE + "Retry";
static const QString JOIN_NODE = KODA_NAMESPACE + "Join";
static const QString LINK_IN_NODE = KODA_NAMESPACE + "Link in";
static const QString LINK_OUT_NODE = KODA_NAMESPACE + "Link out";
static const QString CONTINUE_NODE = KODA_NAMESPACE + "Continue";
static const QString START_NODE = KODA_NAMESPACE + "Start";
static const QString SUCCESS_NODE = KODA_NAMESPACE + "Success";
static const QString TERMINATE_NODE = KODA_NAMESPACE + "Terminate";
static const QString FAILURE_NODE = KODA_NAMESPACE + "Failure";
static const QString TASK_NODE = KODA_NAMESPACE + "Task";

static const QString AND_VERIFICATION_NODE = KODA_NAMESPACE + "And";
static const QString OR_VERIFICATION_NODE = KODA_NAMESPACE + "Or";
static const QString IMPLIES_VERIFICATION_NODE = KODA_NAMESPACE + "Implies";
static const QString UNTIL_VERIFICATION_NODE = KODA_NAMESPACE + "Until";
static const QString UNLESS_VERIFICATION_NODE = KODA_NAMESPACE + "Unless";
static const QString NOT_VERIFICATION_NODE = KODA_NAMESPACE + "Not";
static const QString EVENTUALLY_VERIFICATION_NODE = KODA_NAMESPACE + "Eventually";
static const QString IMMEDIATELY_VERIFICATION_NODE = KODA_NAMESPACE + "Immediately after";
static const QString IF_VERIFICATION_NODE = KODA_NAMESPACE + "If";
static const QString BETWEEN_VERIFICATION_NODE = KODA_NAMESPACE + "Between";
static const QString STARTED_VERIFICATION_NODE = KODA_NAMESPACE + "Started";
static const QString STOPPED_VERIFICATION_NODE = KODA_NAMESPACE + "Stopped";
static const QString RUNNING_VERIFICATION_NODE = KODA_NAMESPACE + "Running";
static const QString REJECTED_VERIFICATION_NODE = KODA_NAMESPACE + "Rejected";
static const QString ABORTED_VERIFICATION_NODE = KODA_NAMESPACE + "Aborted";
static const QString SUCCEEDED_VERIFICATION_NODE = KODA_NAMESPACE + "Succeeded";
static const QString FAILED_VERIFICATION_NODE = KODA_NAMESPACE + "Failed";
static const QString ALWAYS_VERIFICATION_NODE = KODA_NAMESPACE + "Always";
static const QString NEVER_VERIFICATION_NODE = KODA_NAMESPACE + "Never";
static const QString RESULT_VERIFICATION_NODE = KODA_NAMESPACE + "Result";

}  // namespace ConfigKeys
