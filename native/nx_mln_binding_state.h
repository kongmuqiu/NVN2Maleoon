// Private, included in nx_mln after Storage. The adapter owns all native
// handles. Only four-word stage records and value snapshots cross the C API.
using SlotList=std::vector<NxMlnSeedSlot>;
struct BindingLimits {
    bool ready{};
    MlnGpuProperties gpu{};
    NxMlnStatus load(NxMlnRenderer&);
    NxMlnStatus check(const NxMlnSeedBatch&,size_t&) const;
};
struct NativeLayout {
    NxMlnRenderer* renderer{};
    SlotList slots;
    std::vector<MlnBindingLayout> sets;
    MlnProgramInterface handle{};
    NxMlnStatus create(NxMlnRenderer&,const NxMlnSeedBatch&);
    ~NativeLayout();
};
struct NativeValues {
    SlotList slots;
    std::vector<NxMlnSeedValue> info;
    std::vector<uint8_t> uniforms;
    std::vector<size_t> offsets;
    NxMlnStatus freeze(NxMlnRenderer&,const NxMlnSeedBatch&);
};
struct DrawBindings {
    NxMlnRenderer* renderer{};
    std::vector<MlnBindingSet> sets;
    std::vector<MlnBindingBufferDescriptor> buffers;
    std::vector<MlnBindingImageDescriptor> images;
    std::vector<MlnWriteBindingSet> writes;
    std::vector<NxMlnResourceLease> leases;
    Storage uniform{};
    bool completed{};
    bool storageWrites{};
    NxMlnStatus bind(NxMlnRenderer&,const NativeLayout&,const NativeValues&);
    ~DrawBindings();
};
