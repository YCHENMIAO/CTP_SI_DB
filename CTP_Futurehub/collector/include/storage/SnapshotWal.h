#pragma once
#include "snapshot/CtpSnapshot.h"
#include <filesystem>
#include <mutex>
#include <vector>

using Batch=std::vector<CtpSnapshot>;
class SnapshotWal {
    std::filesystem::path dir;
    std::mutex mutex;
    uint64_t segment=0, reader=0, end=0, offset=0, pending=0, limit;
    int fd=-1;
    std::filesystem::path file(uint64_t id) const;
    void checkpoint(uint64_t id,uint64_t pos);
    void rotate();
public:
    explicit SnapshotWal(std::filesystem::path,uint64_t maxBytes=256ULL<<20);
    ~SnapshotWal();
    void append(const Batch&);
    bool read(Batch&);
    void confirm();
};
