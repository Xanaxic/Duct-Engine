#!/usr/bin/env python3
"""Minimal Bocha Web Search MCP server for Claude Code.

This intentionally uses only Python's standard library so project web search does
not depend on third-party MCP packages whose transitive dependencies can drift.
"""

from __future__ import annotations

import json
import os
import sys
import urllib.error
import urllib.request
from typing import Any


PROTOCOL_VERSION = "2024-11-05"
BOCHA_ENDPOINT = "https://api.bocha.cn/v1/web-search"


def write_message(message: dict[str, Any]) -> None:
    sys.stdout.write(json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def jsonrpc_result(message_id: Any, result: dict[str, Any]) -> None:
    write_message({"jsonrpc": "2.0", "id": message_id, "result": result})


def jsonrpc_error(message_id: Any, code: int, message: str) -> None:
    write_message({"jsonrpc": "2.0", "id": message_id, "error": {"code": code, "message": message}})


def text_result(text: str, *, is_error: bool = False) -> dict[str, Any]:
    return {"content": [{"type": "text", "text": text}], "isError": is_error}


def bocha_search(arguments: dict[str, Any]) -> dict[str, Any]:
    api_key = os.environ.get("BOCHA_API_KEY", "").strip()
    if not api_key:
        return text_result(
            "BOCHA_API_KEY is not set. Set it in your environment before starting Claude Code.",
            is_error=True,
        )

    query = str(arguments.get("query", "")).strip()
    if not query:
        return text_result("Missing required argument: query", is_error=True)

    count = int(arguments.get("count", 10))
    count = max(1, min(count, 50))
    freshness = str(arguments.get("freshness", "noLimit"))
    summary = bool(arguments.get("summary", True))

    payload = {
        "query": query,
        "freshness": freshness,
        "summary": summary,
        "count": count,
    }

    for key in ("include", "exclude"):
        value = arguments.get(key)
        if isinstance(value, list) and value:
            payload[key] = [str(item) for item in value]

    request = urllib.request.Request(
        BOCHA_ENDPOINT,
        data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
        headers={
            "Authorization": f"Bearer {api_key}",
            "Content-Type": "application/json",
        },
        method="POST",
    )

    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            body = response.read().decode("utf-8", errors="replace")
    except urllib.error.HTTPError as error:
        body = error.read().decode("utf-8", errors="replace")
        return text_result(f"Bocha API HTTP {error.code}: {body}", is_error=True)
    except Exception as error:  # noqa: BLE001 - report transport errors through MCP.
        return text_result(f"Bocha API request failed: {error}", is_error=True)

    try:
        data = json.loads(body)
    except json.JSONDecodeError:
        return text_result(body)

    pages = data.get("data", {}).get("webPages", {}).get("value", [])
    if not isinstance(pages, list):
        return text_result(json.dumps(data, ensure_ascii=False, indent=2))

    lines = [f"Query: {query}", ""]
    for index, page in enumerate(pages, start=1):
        if not isinstance(page, dict):
            continue
        title = page.get("name") or page.get("title") or "Untitled"
        url = page.get("url") or ""
        site = page.get("siteName") or page.get("site") or ""
        date = page.get("datePublished") or page.get("dateLastCrawled") or ""
        snippet = page.get("summary") or page.get("snippet") or ""
        meta = " | ".join(part for part in (site, date) if part)
        lines.append(f"[{index}] {title}")
        if url:
            lines.append(str(url))
        if meta:
            lines.append(meta)
        if snippet:
            lines.append(str(snippet))
        lines.append("")

    return text_result("\n".join(lines).strip() or json.dumps(data, ensure_ascii=False, indent=2))


def list_tools() -> dict[str, Any]:
    return {
        "tools": [
            {
                "name": "web_search",
                "description": "Search the web through Bocha API. Use for current information, verification, and source discovery.",
                "inputSchema": {
                    "type": "object",
                    "properties": {
                        "query": {"type": "string", "description": "Search query."},
                        "freshness": {
                            "type": "string",
                            "enum": ["noLimit", "oneDay", "oneWeek", "oneMonth", "oneYear"],
                            "default": "noLimit",
                        },
                        "summary": {"type": "boolean", "default": True},
                        "count": {"type": "integer", "minimum": 1, "maximum": 50, "default": 10},
                        "include": {
                            "type": "array",
                            "items": {"type": "string"},
                            "description": "Optional domains to include.",
                        },
                        "exclude": {
                            "type": "array",
                            "items": {"type": "string"},
                            "description": "Optional domains to exclude.",
                        },
                    },
                    "required": ["query"],
                    "additionalProperties": False,
                },
            }
        ]
    }


def handle_request(request: dict[str, Any]) -> None:
    method = request.get("method")
    message_id = request.get("id")

    if method == "initialize":
        params = request.get("params") if isinstance(request.get("params"), dict) else {}
        protocol_version = params.get("protocolVersion", PROTOCOL_VERSION)
        jsonrpc_result(
            message_id,
            {
                "protocolVersion": protocol_version,
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "duct-bocha-search", "version": "1.0.0"},
            },
        )
        return

    if method == "tools/list":
        jsonrpc_result(message_id, list_tools())
        return

    if method == "tools/call":
        params = request.get("params") if isinstance(request.get("params"), dict) else {}
        name = params.get("name")
        arguments = params.get("arguments") if isinstance(params.get("arguments"), dict) else {}
        if name != "web_search":
            jsonrpc_error(message_id, -32601, f"Unknown tool: {name}")
            return
        jsonrpc_result(message_id, bocha_search(arguments))
        return

    if message_id is not None:
        jsonrpc_error(message_id, -32601, f"Unknown method: {method}")


def main() -> int:
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            request = json.loads(line)
        except json.JSONDecodeError as error:
            jsonrpc_error(None, -32700, f"Parse error: {error}")
            continue
        if isinstance(request, dict):
            handle_request(request)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
