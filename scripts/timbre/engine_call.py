#!/usr/bin/env python3
"""One engine command: engine_call.py <socket> '<json>'  (prints the reply)."""
import json, os, sys
sys.path.insert(0, os.path.dirname(__file__))
from lib import Engine
print(json.dumps(Engine(sys.argv[1], 300).call(json.loads(sys.argv[2]))))
