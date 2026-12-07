"""Offline transport contract tests; never connect to Unreal or create assets."""
import importlib.util
import pathlib
import sys
import types
import unittest
from unittest.mock import Mock

fastmcp = types.ModuleType("mcp.server.fastmcp")
fastmcp.Context = object
sys.modules["mcp.server.fastmcp"] = fastmcp
instance = types.ModuleType("mcp_instance")
instance.mcp = types.SimpleNamespace(tool=lambda: lambda fn: fn)
connection = Mock()
instance.get_unreal_connection = lambda: connection
sys.modules["mcp_instance"] = instance
spec = importlib.util.spec_from_file_location("authoring_tools", pathlib.Path(__file__).with_name("authoring_tools.py"))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class TransportTests(unittest.TestCase):
    def setUp(self):
        connection.reset_mock()
        connection.send_command.side_effect = None
        connection.send_command.return_value = {"success": True}
        module.get_unreal_connection = lambda: connection

    def test_forwarding(self):
        params = {"blueprint_name": "Example"}
        self.assertTrue(module.blueprint_authoring(None, "dump", params)["success"])
        connection.send_command.assert_called_once_with("blueprint_authoring", {"operation": "dump", **params})
        self.assertNotIn("operation", params)

    def test_reject_bad_requests_without_transport(self):
        for op, params in [("unknown", {}), ("dump", {}), ("dump", {"operation": "create_struct"})]:
            self.assertFalse(module.blueprint_authoring(None, op, params)["success"])
        connection.send_command.assert_not_called()

    def test_preserve_editor_error(self):
        response = {"success": False, "error": "Schema rejected connection"}
        connection.send_command.return_value = response
        self.assertIs(module.blueprint_authoring(None, "dump", {"blueprint_name": "Example"}), response)

    def test_transport_failure(self):
        connection.send_command.side_effect = RuntimeError("Disconnected")
        self.assertIn("Disconnected", module.blueprint_authoring(None, "dump", {"blueprint_name": "Example"})["error"])
        module.get_unreal_connection = lambda: None
        self.assertFalse(module.blueprint_authoring(None, "dump", {"blueprint_name": "Example"})["success"])

    def test_empty_default_is_valid(self):
        module.blueprint_authoring(None, "set_pin_default", dict(blueprint_name="Example", graph_name="EventGraph", node_id="id", pin="Text", value=""))
        connection.send_command.assert_called_once()


if __name__ == "__main__":
    unittest.main()
