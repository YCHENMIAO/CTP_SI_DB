#include "DDBConfig.h"
#include "DDBInitializer.h"

#include <cassert>
#include <iostream>
#include <map>
#include <string>

namespace {
bool Contains(const std::string &text, const std::string &part) {
  return text.find(part) != std::string::npos;
}
} // namespace

int main() {
  DDBConfig config;
  DDBInitializer initializer(config);
  const std::string script = initializer.buildInitializationScript();

  assert(Contains(script, "temporalAdd(2019.01.01,0..204,`M)"));
  assert(Contains(script, "database(dbPath,RANGE,monthBoundaries,engine=`TSDB)"));
  assert(Contains(script, "`tradingDay,compression,`symbol`eventTime,ALL"));
  assert(Contains(script, "dict(`eventTime`recvTime`volume"));
  assert(Contains(script, "barTableName=`bar_1m"));
  assert(Contains(script, "`symbol`barStart,LAST"));
  assert(Contains(script, "firstEventTime`firstRecvTime`firstTickId"));
  assert(Contains(script, "lastEventTime`lastRecvTime`lastTickId"));
  assert(Contains(script, "vpTableName=`vp_1m"));
  assert(Contains(script, "vpManifestName=`vp_1m_manifest"));
  assert(Contains(script, "`symbol`barStart`revision`levelIndex,LAST"));
  assert(Contains(script, "totalVolume`unclassifiedVolume`levelCount"));
  assert(Contains(script, "footprintTableName=`footprint_1m"));
  assert(Contains(script, "LONG[],LONG[]"));
  assert(Contains(script, "partitionColumnName"));
  assert(Contains(script, "sortColumns"));
  assert(Contains(script, "expectedTypes=[\"LONG\",\"DATE\""));
  assert(!Contains(script, "HASH"));
  assert(!Contains(script, "2020.01.01..2035.12.31"));
  assert(!Contains(script, "ddbSymbolPartitions"));

  std::map<std::string, std::string> values{{"ddbSymbolPartitions", "bad"}};
  std::string error;
  assert(LoadDDBConfig(values, config, error));

  std::cout << "DolphinDB initialization tests passed\n";
}
