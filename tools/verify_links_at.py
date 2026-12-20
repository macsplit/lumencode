#!/usr/bin/env python3
"""Check the editor query (lumencode-cli --links-at) on the shared fixtures."""
import argparse
import json
from pathlib import Path
import subprocess

repo = Path(__file__).resolve().parent.parent
baseline = repo / "tests/fixtures/baseline"
# root, file, line, name, {list: places that must be in it}
CASES = [
    ("cross_file/cpp", "geometry.h", 3, "circleArea", {"definitions": ["geometry.cpp:3", "geometry.h:3"], "callers": ["report.cpp:5"]}),
    ("cross_file/java", "Invoice.java", 3, "Invoice", {"callers": ["Billing.java:5", "Invoice.java:11"]}),
    ("cross_file/java", "Invoice.java", 14, "amount", {"possible": ["Billing.java:7"]}),
    ("cross_file/php", "Signup.php", 11, "deliver", {"definitions": ["Mailer.php:7"]}),
    ("cross_file/objc", "Basket.m", 10, "stringForCents", {"definitions": ["PriceFormatter.m:8"]}),
    ("cross_file/swift", "Formatter.swift", 7, "formatReceiptLine", {"callers": ["Receipt.swift:2"]}),
    ("cross_file/csharp", "Guard.cs", 5, "NotNull", {"callers": ["OrderService.cs:9"]}),
    ("cross_file/vbnet", "OrderForm.vb", 4, "VatFor", {"definitions": ["TaxRules.vb:2"]}),
    ("webforms_basic", "Default.aspx.cs", 7, "SaveButton_Click", {"callers": ["Default.aspx:9"]}),
    ("qml_basic", "Sample.qml", 10, "accepted", {"callers": ["Sample.qml:19"]}),
    ("web_app", "js/app.js", 4, "handleKey", {"callers": ["index.html:14"], "calls": ["js/app.js:10"]}),
    ("web_app", "index.html", 14, "new-todo", {"links": ["css/style.css:5", "js/app.js:2"]}),
    ("web_app", "css/style.css", 9, "completed", {"links": ["js/app.js:13"]}),
    ("cross_file/fullstack_flask", "static/main.js", 2, "fetch", {"links": ["app.py:6"]}),
]

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--cli", type=Path, required=True)
args = parser.parse_args()
failures = []
for root, name, line, symbol, expected in CASES:
    folder = baseline / root
    output = subprocess.check_output([str(args.cli.resolve()), "--index-project", str(folder), "--links-at", f"{folder / name}:{line}",
                                      "--symbol-name", symbol], text=True, encoding="utf-8", timeout=30)
    result = json.loads(output)
    for group, places in expected.items():
        actual = [f"{item['path']}:{item['line']}" for item in result[group]]
        missing = [place for place in places if place not in actual]
        if missing:
            failures.append(dict(case=f"{root}/{name}:{line} {symbol}", group=group, missing=missing, actual=actual))
print(json.dumps(dict(cases=len(CASES), failures=failures), indent=2))
raise SystemExit(bool(failures))
