#!/usr/bin/env python3
"""Hold the initialize reply until the editor test releases it."""

import json
import os
import re
import sys
import time
from pathlib import Path


def receive():
    length = 0
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None
        if line == b"\r\n":
            return json.loads(sys.stdin.buffer.read(length))
        name, _, value = line.partition(b":")
        if name.lower() == b"content-length":
            length = int(value)


def reply(identifier, **fields):
    message = json.dumps(dict(fields, jsonrpc="2.0", id=identifier)).encode()
    sys.stdout.buffer.write(f"Content-Length: {len(message)}\r\n\r\n".encode() + message)
    sys.stdout.buffer.flush()


def record(event, *args):
    with Path(os.environ["ECODE_TEST_LSP_LOG"]).open("a") as log:
        print(event, *args, file=log)


documents = {}
while request := receive():
    method = request.get("method")
    identifier = request.get("id")
    document = request.get("params", {}).get("textDocument", {})
    uri = document.get("uri")
    if method == "initialize":
        record("initialize")
        release = Path(os.environ["ECODE_TEST_LSP_READY"])
        deadline = time.monotonic() + 12
        while not release.exists() and time.monotonic() < deadline:
            time.sleep(.01)
        reply(identifier, result={"capabilities": {
            "textDocumentSync": 2,
            "documentSymbolProvider": True,
            "foldingRangeProvider": True,
            "semanticTokensProvider": {
                "legend": {"tokenTypes": ["variable"], "tokenModifiers": []},
                "full": True,
            },
        }})
    elif method == "textDocument/didOpen":
        symbol = re.search(r"int (\w+)", document["text"])[1]
        documents[uri] = symbol
        record("open", symbol)
    elif method == "textDocument/didClose":
        record("close", documents.pop(uri, "unopened"))
    elif method in ("textDocument/documentSymbol", "textDocument/foldingRange",
                    "textDocument/semanticTokens/full"):
        if uri not in documents:
            record("rejected", method)
            reply(identifier, error={"code": -32602, "message": "Document must be open"})
            continue
        symbol = documents[uri]
        record(method.rsplit("/", 1)[1], symbol)
        if method == "textDocument/documentSymbol":
            span = {"start": {"line": 0, "character": 4},
                    "end": {"line": 0, "character": 4 + len(symbol)}}
            reply(identifier, result=[{"name": symbol, "kind": 13, "range": span,
                                       "selectionRange": span}])
        elif method == "textDocument/foldingRange":
            reply(identifier, result=[{"startLine": 1, "endLine": 4}])
        else:
            reply(identifier, result={"data": [0, 4, len(symbol), 0, 0]})
    elif method == "exit":
        break
    elif identifier is not None:
        reply(identifier, result=None)
