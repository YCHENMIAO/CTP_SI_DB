#!/usr/bin/env python3
"""Opt-in, read-only validation of the local DolphinDB market tick schema."""

import os
import sys


SKIP = 77


if os.environ.get("DDB_INTEGRATION") != "1":
    print("SKIP: set DDB_INTEGRATION=1 to run the DolphinDB integration test")
    raise SystemExit(SKIP)

try:
    import dolphindb as ddb
except ImportError:
    print("SKIP: dolphindb Python package is not installed")
    raise SystemExit(SKIP)

session = ddb.session()
if not session.connect(
    os.environ.get("DDB_HOST", "127.0.0.1"),
    int(os.environ.get("DDB_PORT", "8848")),
    os.environ.get("DDB_USER", "admin"),
    os.environ.get("DDB_PASSWORD", "123456"),
):
    raise RuntimeError("Unable to connect to DolphinDB")

db_schema = session.run('schema(database("dfs://market_tick"))')
table_schema = session.run('schema(loadTable("dfs://market_tick",`tick))')
bar_schema = session.run('schema(loadTable("dfs://market_tick",`bar_1m))')
vp_schema = session.run('schema(loadTable("dfs://market_tick",`vp_1m))')
vpm_schema = session.run('schema(loadTable("dfs://market_tick",`vp_1m_manifest))')


def values(value):
    if isinstance(value, str):
        return [value]
    return list(value)

assert db_schema["engineType"] == "TSDB"
assert values(db_schema["partitionTypeName"]) == ["RANGE"]
boundaries = db_schema["partitionSchema"]
assert len(boundaries) == 205
assert str(boundaries[0])[:10] == "2019-01-01"
assert str(boundaries[-1])[:10] == "2036-01-01"
assert values(table_schema["partitionColumnName"]) == ["tradingDay"]
assert values(table_schema["sortColumns"]) == ["symbol", "eventTime"]
assert table_schema["keepDuplicates"] == "ALL"
assert values(bar_schema["partitionColumnName"]) == ["tradingDay"]
assert values(bar_schema["sortColumns"]) == ["symbol", "barStart"]
assert bar_schema["keepDuplicates"] == "LAST"
bar_columns = values(bar_schema["colDefs"]["name"])
for name in ("firstEventTime", "firstRecvTime", "firstTickId",
             "lastEventTime", "lastRecvTime", "lastTickId"):
    assert name in bar_columns
assert values(vp_schema["partitionColumnName"]) == ["tradingDay"]
assert values(vp_schema["sortColumns"]) == ["symbol", "barStart", "revision", "levelIndex"]
assert vp_schema["keepDuplicates"] == "LAST"
assert values(vpm_schema["sortColumns"]) == ["symbol", "barStart", "revision"]
assert vpm_schema["keepDuplicates"] == "LAST"

session.run('exec count(*) from loadTable("dfs://market_tick",`tick)')
session.run('exec count(*) from loadTable("dfs://market_tick",`tick) where tradingDay=2026.08.19')
session.run('exec count(*) from loadTable("dfs://market_tick",`bar_1m)')
session.run('exec count(*) from loadTable("dfs://market_tick",`vp_1m)')
session.run('exec count(*) from loadTable("dfs://market_tick",`vp_1m_manifest)')
print("DolphinDB integration test passed")
