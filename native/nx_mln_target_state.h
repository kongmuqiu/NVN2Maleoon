// Private storage for completed, user-named render attachments. All GPU
// objects are owned by their originating renderer, never by an address key.
struct TargetPlane {
    NxMlnRenderer* owner{};
    uint64_t serial{},version{};
    uint32_t width{},height{},references{};
    MlnFormat format{};
    uint32_t pixelBytes{};
    bool depth{},exposed{},cpuVisible{};
    MlnImageLayout layout{};
    Storage storage{},pixels{};
    MlnResourceView view{};
    std::unique_ptr<TargetPlane> next;
    void destroy(NxMlnRenderer&);
};
struct Frame;
struct InitialTarget {
    Storage staging{};
    MlnObjectGroup groups[3]{};
    MlnDataGraph graph{};
    MlnImageMemoryBarrier transition[2]{};
    MlnBufferImageCopyRegion region{};
    MlnCopyBufferToImageDescriptor copy{};
    MlnTransferCommandDescriptor command{};
    NxMlnStatus build(NxMlnRenderer&,TargetPlane&,MlnResource);
    void release(NxMlnRenderer&);
};
struct TargetWrite {
    enum Store : uint8_t { Preserve,Discard,Read,Reload,Window,Effect,Segment };
    Store store{Preserve};
    bool observed{};
    bool reuseClear{};
    std::unique_ptr<InitialTarget> upload;
    std::unique_ptr<TargetPlane> fresh;
    TargetPlane* load{};
    Frame* prior{};
    bool sampled{};
    uint32_t consumers{};
    uint64_t futureVersion{};
    TargetPlane* plane() const {return load?load:fresh.get();}
    bool matches(uint64_t value) const {return plane() && plane()->serial==value;}
};
struct TargetStore {
    bool recycle{};
    NxMlnReuseStats reused{};
    bool safeStores{};
    NxMlnStoreStats stores{};
    bool bindingSample{};
    bool defer{};
    NxMlnWindowTarget window{};
    void* windowUser{};
    NxMlnReadbackStats stats{};
    NxMlnTargetSource source{};
    void* user{};
    std::unique_ptr<TargetPlane> first;
    uint64_t version{};
    uint64_t leases{};
    struct Transition {
        TargetPlane* plane{};
        MlnImageLayout layout{};
        MlnObjectGroup group{};
        MlnObjectGroup read{},visible{};
        Storage pixels{};
        MlnDataGraph graph{};
        MlnSchedulingGraph schedule{};
        MlnTimeline done{};
        NxMlnStatus finish(NxMlnRenderer&,uint64_t);
        void clear(NxMlnRenderer&);
    } transition;
    TargetPlane* find(uint64_t serial) const;
    void clear(NxMlnRenderer&);
    void erase(NxMlnRenderer&,uint64_t);
    NxMlnStatus move(NxMlnRenderer&,TargetPlane&,MlnImageLayout,bool download=false);
    NxMlnStatus prepare(NxMlnRenderer&,TargetWrite&,uint64_t,bool depth,bool clear,MlnFormat,uint32_t,
                        uint32_t width,uint32_t height,Frame* prior);
    void finish(NxMlnRenderer&,TargetWrite&,Storage&,MlnResourceView&,Storage*,bool keep);
};
