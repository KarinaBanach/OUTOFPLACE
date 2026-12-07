"""Reusable graph/struct/animation authoring. Requires matching C++ handler."""
from typing import Any, Dict
from mcp.server.fastmcp import Context
from mcp_instance import mcp, get_unreal_connection

REQUIRED = {
    "dump": ("blueprint_name",),
    "inspect_struct": ("asset_path",),
    "create_struct": ("asset_path",),
    "add_struct_member": ("asset_path", "name", "category"),
    "create_anim_blueprint": ("asset_path", "skeleton_path"),
    "add_variable": ("blueprint_name", "name", "category"),
    "create_function": ("blueprint_name", "name"),
    "add_node": ("blueprint_name", "graph_name", "kind"),
    "add_parameter": ("blueprint_name", "graph_name", "node_id", "name", "category"),
    "connect": ("blueprint_name", "graph_name", "node_id", "pin", "target_node_id", "target_pin"),
    "delete_node": ("blueprint_name", "graph_name", "node_id"),
    "disconnect": ("blueprint_name", "graph_name", "node_id", "pin"),
    "expose_anim_pin": ("blueprint_name", "graph_name", "node_id", "pin"),
    "set_pin_default": ("blueprint_name", "graph_name", "node_id", "pin", "value"),
}


@mcp.tool()
def blueprint_authoring(ctx: Context, operation: str, parameters: Dict[str, Any]) -> Dict[str, Any]:
    """Author reusable K2 graphs, User Defined Structs, and AnimGraphs.

    Operations and required parameters:
      dump: blueprint_name (all graphs, actual classes, GUIDs, pins, links).
      create_struct/inspect_struct: asset_path (/Game/Folder/Asset).
      add_struct_member: asset_path, name, category, optional type_path, array.
      create_anim_blueprint: asset_path, skeleton_path, optional full parent_class.
      add_variable: blueprint_name, name, category, optional type_path, array, editable.
      create_function: blueprint_name, name.
      add_node: blueprint_name, graph_name, kind; optional x/y and kind-specific fields.
      add_parameter: blueprint_name, graph_name, node_id, name, category/type_path/array.
      connect: blueprint_name, graph_name, node_id, pin, target_node_id, target_pin.
      delete_node: blueprint_name, graph_name, node_id.
      disconnect/expose_anim_pin: blueprint_name, graph_name, node_id, pin.
      set_pin_default: blueprint_name, graph_name, node_id, pin, value (string).

    Node kinds: branch, sequence (pin_count), select, reroute, self,
    make_array (pin_count), array_get, function_result,
    custom_event (name), variable_get/variable_set (name), cast (class_path),
    call_function (owner_class full path or self, function reflection name),
    for_loop, for_each_loop, for_loop_with_break, for_each_loop_with_break,
    make_struct/break_struct (struct_path), pose_snapshot (mode pin/named,
    snapshot_name for named), pose_blend, pose_select_bool.
    Math/comparison/array library operations use call_function.

    Types: bool,int,int64,byte,float,double,string,name,text,vector,rotator,
    transform,linearcolor,object,class,struct. Last three need type_path.
    Pin names/IDs must come from readback. Connections never replace links
    or insert conversion nodes implicitly. Pose nodes require AnimGraph schema.
    Creation refuses existing packages. Unsupported types return errors.
    Commands dirty assets but do not save. Compile using compile_blueprint;
    inspect errors/warnings before saving. No automatic compile of graph edits.
    """
    if operation not in REQUIRED:
        return {"success": False, "error": f"Unsupported authoring operation: {operation}"}
    if "operation" in parameters:
        return {"success": False, "error": "parameters cannot override operation"}
    missing = [key for key in REQUIRED[operation] if key not in parameters or parameters[key] is None or (key != "value" and parameters[key] == "")]
    if missing:
        return {"success": False, "error": "Missing parameters: " + ", ".join(missing)}
    try:
        unreal = get_unreal_connection()
        if not unreal:
            return {"success": False, "error": "Unreal Editor connection unavailable"}
        response = unreal.send_command("blueprint_authoring", {**parameters, "operation": operation})
        return response if response else {"success": False, "error": "No response from blueprint_authoring"}
    except Exception as exc:
        return {"success": False, "error": f"blueprint_authoring failed: {exc}"}
