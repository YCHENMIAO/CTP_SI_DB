#include "storage/SnapshotWal.h"
#include <fcntl.h>
#include <unistd.h>
#include <fstream>
#include <array>
#include <stdexcept>
#include <iostream>
namespace fs=std::filesystem;
namespace {
struct Header {uint32_t version,recordSize,count,crc;};
constexpr uint32_t version=0x43545001;
uint32_t checksum(const Batch& b){
    static const auto lut=[]{
        std::array<uint32_t,256> t{};
        for(unsigned i=0;i<t.size();++i){
            uint32_t c=i;
            for(int j=0;j<8;++j)c=(c>>1)^((c&1)?0xedb88320u:0);
            t[i]=c;
        }
        return t;
    }();
    auto p=reinterpret_cast<const unsigned char*>(b.data());
    uint32_t c=~0u;
    for(size_t i=0;i<b.size()*sizeof(CtpSnapshot);++i)c=lut[(c^p[i])&255]^(c>>8);
    return ~c;
}
void put(int fd,const void* data,size_t n){
    auto p=static_cast<const char*>(data);
    while(n){
        auto r=::write(fd,p,n);
        if(r<0 && errno==EINTR)continue;
        if(r<=0)throw std::runtime_error("WAL write failed");
        n-=r;p+=r;
    }
}
void syncDirectory(const fs::path& dir){
    int d=open(dir.c_str(),O_RDONLY|O_DIRECTORY);
    if(d<0)throw std::runtime_error("WAL directory inaccessible");
    int rc=fsync(d);close(d);
    if(rc)throw std::runtime_error("WAL directory sync failed");
}
}
fs::path SnapshotWal::file(uint64_t id)const{return dir/(std::to_string(id)+".wal");}
SnapshotWal::SnapshotWal(fs::path path,uint64_t maxBytes):dir(path),limit(maxBytes){
    fs::create_directories(dir);
    if(fs::exists(dir/"checkpoint")){
        std::ifstream in(dir/"checkpoint");
        if(!(in>>reader>>offset)||!reader||!fs::exists(file(reader))||offset>fs::file_size(file(reader)))
            throw std::runtime_error("Invalid WAL checkpoint");
    }
    for(const auto& f:fs::directory_iterator(dir)){
        if(f.path().extension()!=".wal")continue;
        uint64_t id=std::stoull(f.path().stem());
        segment=std::max(segment,id);
    }
    if(!reader)reader=1;
    rotate();
}
SnapshotWal::~SnapshotWal(){if(fd>=0)close(fd);}
void SnapshotWal::rotate(){
    if(fd>=0)close(fd);
    fd=open(file(++segment).c_str(),O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0)throw std::runtime_error("Cannot create WAL segment");
    end=0;syncDirectory(dir);
}
void SnapshotWal::checkpoint(uint64_t id,uint64_t pos){
    auto temp=dir/"checkpoint.tmp";
    auto body=std::to_string(id)+" "+std::to_string(pos)+"\n";
    int f=open(temp.c_str(),O_CREAT|O_TRUNC|O_WRONLY,0600);
    try{
        put(f,body.data(),body.size());
        if(fdatasync(f))throw std::runtime_error("Checkpoint sync failed");
    }catch(...){close(f);throw;}
    close(f);
    fs::rename(temp,dir/"checkpoint");
    syncDirectory(dir);
    reader=id;offset=pos;
}
void SnapshotWal::append(const Batch& b){
    if(b.empty()||b.size()>10000)throw std::runtime_error("Invalid WAL batch");
    Header h{version,sizeof(CtpSnapshot),uint32_t(b.size()),checksum(b)};
    std::lock_guard lock(mutex);
    size_t bytes=b.size()*sizeof(CtpSnapshot);
    if(end && end+sizeof(h)+bytes>limit)rotate();
    put(fd,&h,sizeof(h));put(fd,b.data(),bytes);
    if(fdatasync(fd))throw std::runtime_error("WAL sync failed");
    end+=sizeof(h)+bytes;
}
bool SnapshotWal::read(Batch& b){
    std::lock_guard lock(mutex);
    while(reader<segment && offset==fs::file_size(file(reader))){
        auto old=file(reader);
        if(!fs::exists(file(reader+1)))throw std::runtime_error("Missing WAL segment");
        checkpoint(reader+1,0);
        fs::remove(old); // only sealed, fully acknowledged segments
    }
    if(reader==segment && offset==end)return false;
    auto p=file(reader);
    std::ifstream in(p,std::ios::binary);
    in.seekg(offset);
    Header h{};
    if(in.read(reinterpret_cast<char*>(&h),sizeof(h)) && h.version==version &&
       h.recordSize==sizeof(CtpSnapshot) && h.count && h.count<=10000){
        b.resize(h.count);
        if(in.read(reinterpret_cast<char*>(b.data()),b.size()*sizeof(CtpSnapshot)) &&
           checksum(b)==h.crc){
            pending=uint64_t(in.tellg());
            return true;
        }
    }
    // Never skip a corrupt or torn batch. Keep an isolated copy for repair.
    fs::copy_file(p,p.string()+".bad",fs::copy_options::skip_existing);
    throw std::runtime_error("WAL checksum/version failure at "+p.string()+":"+std::to_string(offset));
}
void SnapshotWal::confirm(){
    std::lock_guard lock(mutex);
    if(pending<=offset)throw std::runtime_error("No pending WAL batch");
    checkpoint(reader,pending);
    pending=0;
}
