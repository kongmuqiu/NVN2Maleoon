// Private state included in namespace nx_mln. A draw packet owns every
// pointer passed to the native stream table until its submission retires.
struct NativeVertices {
    NxMlnVertexLayout layout{};
    MlnVertexInputState input{};
    MlnVertexInputBindingState bindings[NX_MLN_VERTEX_SLOTS]{};
    MlnVertexInputAttributeState attributes[NX_MLN_VERTEX_SLOTS]{};
    uint32_t stream[NX_MLN_VERTEX_SLOTS]{};
    uint64_t lastByte[NX_MLN_VERTEX_SLOTS]{};
    uint32_t alignment[NX_MLN_VERTEX_SLOTS]{};
    NxMlnStatus configure(NxMlnRenderer&,const NxMlnVertexLayout&);
    bool same(const NxMlnVertexLayout&) const;
};
struct VertexVariant {
    NativeVertices format;
    MlnGraphicsProgramState state{};
    MlnProgram program{};
    MlnDevice device{};
    PFN_MlnDestroyProgram destroy{};
    std::unique_ptr<VertexVariant> next;
    ~VertexVariant() {if (program) destroy(device,program);}
};
struct VertexPacket {
    MlnResource resources[NX_MLN_VERTEX_SLOTS]{};
    MlnDeviceSize starts[NX_MLN_VERTEX_SLOTS]{};
    MlnDeviceSize sizes[NX_MLN_VERTEX_SLOTS]{};
    MlnDeviceSize strides[NX_MLN_VERTEX_SLOTS]{};
    std::unique_ptr<VertexVariant> transient;
};
