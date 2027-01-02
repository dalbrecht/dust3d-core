#ifndef DUST3D_NATIVE_ENGINE_BRIDGE_H_
#define DUST3D_NATIVE_ENGINE_BRIDGE_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** An owning, immutable mesh handle. Release with dust3d_mesh_destroy. */
typedef struct Dust3DMesh Dust3DMesh;

/** Independent owning indexed buffers. Release with dust3d_indexed_mesh_destroy. */
typedef struct Dust3DIndexedMesh Dust3DIndexedMesh;

typedef struct Dust3DVertex {
    float position[3];
    float normal[3];
    float color[4];
} Dust3DVertex;

typedef enum Dust3DStatus {
    DUST3D_STATUS_OK = 0,
    DUST3D_STATUS_INVALID_DOCUMENT = 1,
    DUST3D_STATUS_UNSUPPORTED_ASSET = 2,
    DUST3D_STATUS_GENERATION_FAILED = 3,
    DUST3D_STATUS_LIMIT_EXCEEDED = 4,
    /** Generation succeeded but produced no triangles, such as an unfilled isolated loop. */
    DUST3D_STATUS_NO_GEOMETRY = 5,
    /** An opt-in operation observed its cooperative cancellation token. */
    DUST3D_STATUS_CANCELLED = 6
} Dust3DStatus;

typedef struct Dust3DError {
    Dust3DStatus status;
    char message[512];
} Dust3DError;

/** Owned geometry plus unassociated source surface attributes; release with the matching destroy function. */
typedef struct Dust3DImportedSurfaceMesh Dust3DImportedSurfaceMesh;
#define DUST3D_DEFAULT_IMPORTED_SURFACE_PAYLOAD_BYTES 67108864
#define DUST3D_MAX_IMPORTED_SURFACE_PAYLOAD_BYTES 268435456

/** Catalog membership, not a guarantee of unique Boolean surface provenance. */
typedef enum Dust3DSurfaceComponentKind {
    DUST3D_SURFACE_COMPONENT_UNKNOWN = 0,
    DUST3D_SURFACE_COMPONENT_ORIGINAL = 1,
    DUST3D_SURFACE_COMPONENT_GENERATED = 2
} Dust3DSurfaceComponentKind;

/** Source-matched options. Zero selects 64 MiB; maximum 256 MiB.
 * Charges retained roots, geometry/attribute/catalog capacities and identity strings.
 * Excludes allocator bookkeeping and temporary decoder/generator/lookup workspace;
 * this is not a process memory cap. struct_size must equal sizeof this structure.
 */
typedef struct Dust3DImportedSurfaceOptions {
    size_t struct_size;
    size_t maximum_payload_bytes;
} Dust3DImportedSurfaceOptions;

/** RGB numerical encoding. Alpha is always linear and unassociated. */
typedef enum Dust3DSurfaceColorEncoding {
    DUST3D_SURFACE_COLOR_SRGB = 0,
    DUST3D_SURFACE_COLOR_LINEAR = 1
} Dust3DSurfaceColorEncoding;

/** One record per exported triangle, in the same expanded corner order.
 * uv_known is 0/1; unknown UVs are zero. Known UVs are finite authored coordinates,
 * possibly outside [0,1], not normalized atlas coordinates. color is finite straight
 * RGBA in [0,1], independent of material factors/image samples and preview opacity.
 * color_encoding distinguishes glTF linear vertex RGB from inherited sRGB fallback
 * RGB. Transfer performs no RGB conversion. Mixed uncolored glTF primitives use
 * neutral white in the model's linear vertex-color channel.
 * Model/component indices reference this owner's catalogs; SIZE_MAX means unknown.
 * A known model can have no UVs. Generated bridges never invent model/UV ownership.
 */
typedef struct Dust3DImportedSurfaceTriangle {
    double uv[3][2];
    double color[3][4];
    uint8_t uv_known;
    Dust3DSurfaceColorEncoding color_encoding;
    size_t model_index;
    size_t component_index;
} Dust3DImportedSurfaceTriangle;

/** Generate complete geometry and copy aligned source attributes under the engine lock.
 * bytes is borrowed only during this call. Returns NULL and an original typed error
 * for invalid/unsupported input, limits, allocation or generation failure. Exceptions
 * never cross C. Does not decode pixels, pack UVs, apply material factors or bake.
 * Example: zero-initialize options, set struct_size, load, inspect, then destroy.
 */
Dust3DImportedSurfaceMesh* dust3d_imported_surface_mesh_load(const uint8_t* bytes, size_t size,
    const Dust3DImportedSurfaceOptions* options, Dust3DError* error);
/** Release all retained buffers; NULL is safe. */
void dust3d_imported_surface_mesh_destroy(Dust3DImportedSurfaceMesh* mesh);
/** Borrowed geometry, never destroy separately; NULL owner returns NULL. */
const Dust3DMesh* dust3d_imported_surface_mesh_geometry(const Dust3DImportedSurfaceMesh* mesh);
/** Borrowed immutable records until owner destruction; NULL/empty returns NULL. */
const Dust3DImportedSurfaceTriangle* dust3d_imported_surface_mesh_triangles(const Dust3DImportedSurfaceMesh* mesh);
/** Exported triangle count; zero for NULL. */
size_t dust3d_imported_surface_mesh_triangle_count(const Dust3DImportedSurfaceMesh* mesh);
/** Resolved GLB model catalog count; zero for NULL. */
size_t dust3d_imported_surface_mesh_model_count(const Dust3DImportedSurfaceMesh* mesh);
/** Borrowed terminated, case-preserving resolved model ID; NULL/out-of-range returns NULL. */
const char* dust3d_imported_surface_mesh_model_id(const Dust3DImportedSurfaceMesh* mesh, size_t index);
/** Original/generated component catalog count; zero for NULL. */
size_t dust3d_imported_surface_mesh_component_count(const Dust3DImportedSurfaceMesh* mesh);
/** Borrowed terminated opaque component key; NULL/out-of-range returns NULL. */
const char* dust3d_imported_surface_mesh_component_id(const Dust3DImportedSurfaceMesh* mesh, size_t index);
/** Catalog classification; UNKNOWN for NULL/out-of-range. */
Dust3DSurfaceComponentKind dust3d_imported_surface_mesh_component_kind(const Dust3DImportedSurfaceMesh* mesh, size_t index);
/** Conservative retained payload including geometry; zero for NULL. */
size_t dust3d_imported_surface_mesh_payload_bytes(const Dust3DImportedSurfaceMesh* mesh);

/** Immutable imported material/image metadata owner; no geometry or pixel decoding.
 * Release with dust3d_imported_assets_destroy. Source-matched prototype ABI.
 */
typedef struct Dust3DImportedAssets Dust3DImportedAssets;

typedef enum Dust3DImportedAlphaMode {
    DUST3D_IMPORTED_ALPHA_OPAQUE = 0,
    DUST3D_IMPORTED_ALPHA_MASK = 1,
    DUST3D_IMPORTED_ALPHA_BLEND = 2
} Dust3DImportedAlphaMode;

/** Borrowed, untrusted encoded storage; MIME is declared by GLB, not pixel validation.
 * PNG/JPEG data must be validated/decoded at the caller's platform boundary.
 * Absent images have NULL pointers and zero byte_count.
 */
typedef struct Dust3DImportedEncodedImageView {
    const char* mime_type;
    const uint8_t* bytes;
    size_t byte_count;
} Dust3DImportedEncodedImageView;

/** Copied glTF factors and sampler state, plus views borrowed from the owner.
 * Factors are unpremultiplied source values; no material application is implied.
 * Filter-presence flags distinguish unspecified filtering from explicit GL constants.
 * Without a sampler, its flags/values are zero; an image binding has a sampler
 * with glTF repeat defaults even when the source omits a sampler object.
 */
typedef struct Dust3DImportedMaterialView {
    const char* model_id;
    double base_color[4];
    double metallic;
    double roughness;
    double emissive[3];
    Dust3DImportedAlphaMode alpha_mode;
    double alpha_cutoff;
    uint32_t is_double_sided;
    uint32_t has_sampler;
    uint32_t has_magnification_filter;
    uint32_t magnification_filter;
    uint32_t has_minification_filter;
    uint32_t minification_filter;
    uint32_t wrap_s;
    uint32_t wrap_t;
    Dust3DImportedEncodedImageView image;
} Dust3DImportedMaterialView;

/** Original opaque identities, not UUID-collapsed spellings. A NULL component_id
 * with non-NULL part_id represents an imported part with no component instance.
 * model_index refers to this owner's material records. No ordering is promised.
 */
typedef struct Dust3DImportedBindingView {
    const char* component_id;
    const char* part_id;
    size_t model_index;
} Dust3DImportedBindingView;

#define DUST3D_DEFAULT_IMPORTED_ASSET_PAYLOAD_BYTES 67108864
#define DUST3D_MAX_IMPORTED_ASSET_PAYLOAD_BYTES 268435456

/** NULL options and zero maximum_payload_bytes select the nonzero default.
 * struct_size must be at least sizeof(Dust3DImportedAssetOptions).
 * Output quota counts owned object/record/identity/buffer capacities, excluding
 * allocator bookkeeping, parser/generator workspace and temporary lookup indexes.
 * Existing input/decoded-model limits apply separately; this is not an RSS bound.
 */
typedef struct Dust3DImportedAssetOptions {
    size_t struct_size;
    size_t maximum_payload_bytes;
} Dust3DImportedAssetOptions;

/** Resolve required models and copy/move their materials into an independent owner.
 * Does not generate geometry, decode image pixels, or apply/bake materials.
 * Original input is unchanged and borrowed only during this call. All engine
 * entry points serialize inherited globals. Optional caches are not involved.
 * @param bytes Readable complete archive storage (NULL is invalid).
 * @param size Archive length, subject to the existing 256 MiB input limit.
 * @param options Optional validated output quota.
 * @param error Optional initialized status/original diagnostic.
 * @return Owner or NULL for malformed, unsupported, over-budget or allocation failure.
 * Missing/malformed required assets retain their cause before output quota checks.
 * Never throws across C. Copy borrowed views before destroying their owner.
 * Example: Dust3DImportedAssets* assets = dust3d_imported_assets_load(data, size, NULL, &error);
 */
Dust3DImportedAssets* dust3d_imported_assets_load(const uint8_t* bytes, size_t size, const Dust3DImportedAssetOptions* options, Dust3DError* error);
/** Release a quiescent owner. NULL accepted; destruction cannot race any use. */
void dust3d_imported_assets_destroy(Dust3DImportedAssets* assets);
/** Required unique model-material count; NULL returns zero. */
size_t dust3d_imported_assets_model_count(const Dust3DImportedAssets* assets);
/** Instance/uninstanced-part binding count; NULL returns zero. */
size_t dust3d_imported_assets_binding_count(const Dust3DImportedAssets* assets);
/** Accounted retained output payload; NULL returns zero. */
size_t dust3d_imported_assets_payload_bytes(const Dust3DImportedAssets* assets);
/** Return copied factors plus owner-borrowed strings/image bytes.
 * NULL/out-of-range returns a zeroed view with NULL model_id. All non-NULL
 * pointers remain valid until owner destruction, independent of subsequent loads.
 * Example: Dust3DImportedMaterialView material = dust3d_imported_assets_material(assets, 0);
 */
Dust3DImportedMaterialView dust3d_imported_assets_material(const Dust3DImportedAssets* assets, size_t index);
/** Return owner-borrowed original identities. NULL/out-of-range returns a zeroed
 * view with NULL part_id. Lifetimes match dust3d_imported_assets_material.
 */
Dust3DImportedBindingView dust3d_imported_assets_binding(const Dust3DImportedAssets* assets, size_t index);

/** One-shot cooperative cancellation state, independent of the engine lock.
 * The caller must retain the token until the operation and all concurrent cancel/query
 * calls finish. Destruction must never race any use. Tokens cannot be reset/reused
 * for a new operation once cancelled. No hard cancellation latency is promised.
 */
typedef struct Dust3DCancellationToken Dust3DCancellationToken;

/** Create an initially uncancelled token. NULL on allocation failure; optional error
 * is initialized and receives LIMIT_EXCEEDED with its cause. Never throws.
 * Example: Dust3DCancellationToken* token = dust3d_cancellation_token_create(&error);
 */
Dust3DCancellationToken* dust3d_cancellation_token_create(Dust3DError* error);
/** Atomically request cancellation; repeat calls and NULL are accepted. Does not
 * acquire the engine lock. Safe concurrently with operations and queries on token.
 */
void dust3d_cancellation_token_cancel(Dust3DCancellationToken* token);
/** Read cancellation state (0 or 1); NULL returns 0. Does not acquire the engine lock. */
int dust3d_cancellation_token_is_cancelled(const Dust3DCancellationToken* token);
/** Release a quiescent token after all operations/cancel/query calls finish. NULL accepted. */
void dust3d_cancellation_token_destroy(Dust3DCancellationToken* token);

/** Optional per-expanded-corner source hints; not exact surface ownership. */
typedef enum Dust3DSourceKind {
    DUST3D_SOURCE_UNKNOWN = 0,
    DUST3D_SOURCE_NODE_HINT = 1,
    DUST3D_SOURCE_WEIGHTED_HINT = 2,
    DUST3D_SOURCE_AMBIGUOUS = 3
} Dust3DSourceKind;

/** A corner's range in the independent influence buffer. */
typedef struct Dust3DSourceCorner {
    Dust3DSourceKind kind;
    size_t first_influence;
    size_t influence_count;
} Dust3DSourceCorner;

/** Original document identity index, or SIZE_MAX for unknown/ambiguous identity.
 * Weights are inherited finite nonnegative values, not renormalized by export.
 */
typedef struct Dust3DSourceInfluence {
    Dust3DSourceKind kind;
    size_t source_index;
    float weight;
} Dust3DSourceInfluence;

/** Opt-in source output owner. Release only with dust3d_sourced_mesh_destroy. */
typedef struct Dust3DSourcedMesh Dust3DSourcedMesh;

/** Source payload defaults and hard maximum, in bytes. */
#define DUST3D_DEFAULT_SOURCE_PAYLOAD_BYTES 67108864
#define DUST3D_MAX_SOURCE_PAYLOAD_BYTES 268435456

/** Source-matched options. struct_size must equal sizeof(Dust3DSourceOptions).
 * maximum_payload_bytes bounds source identity records/strings, corners and influences;
 * zero selects 64 MiB, values above 256 MiB are rejected. Geometry, lookup workspace,
 * allocator overhead and container capacity growth are outside this logical payload budget.
 */
typedef struct Dust3DSourceOptions {
    size_t struct_size;
    size_t maximum_payload_bytes;
} Dust3DSourceOptions;

/** Generate independent geometry and optional quantized node association hints.
 * Sources use original opaque document keys, including non-hex legacy identifiers.
 * Generated/mirrored/interpolated identities absent from original membership remain
 * UNKNOWN; multiple original keys sharing one engine identity are AMBIGUOUS.
 * Position associations use inherited 1e-5 truncation buckets: hints can collide,
 * and Boolean-generated surfaces may have no association. No exact ownership claim.
 * Weighted hints preserve every entry, including individually unknown/ambiguous ones.
 * @param bytes Complete archive bytes, borrowed during this serialized call.
 * @param size Archive size; ordinary 256 MiB input limit applies.
 * @param options Required correctly sized options, borrowed during the call.
 * @param error Optional diagnostic, initialized on entry. Never throws.
 * @return Independent owner or NULL; INVALID_DOCUMENT for missing/invalid options,
 * LIMIT_EXCEEDED for source budget/allocation limits, normal load errors otherwise.
 * Source payload failures fail this opt-in call only; legacy load remains unchanged.
 * @code
 * Dust3DSourceOptions options = { sizeof(Dust3DSourceOptions), 0 };
 * Dust3DSourcedMesh* owner = dust3d_sourced_mesh_load(bytes, size, &options, &error);
 * if (owner != NULL) {
 *     const Dust3DMesh* geometry = dust3d_sourced_mesh_geometry(owner);
 *     Dust3DIndexedMesh* indexed = dust3d_mesh_create_indexed(geometry, 0, &error);
 *     // Copy corner records and identity strings before releasing owner.
 *     dust3d_sourced_mesh_destroy(owner); // Also releases borrowed geometry.
 *     dust3d_indexed_mesh_destroy(indexed); // Independent copy, or NULL on error.
 * }
 * @endcode
 */
Dust3DSourcedMesh* dust3d_sourced_mesh_load(const uint8_t* bytes, size_t size, const Dust3DSourceOptions* options, Dust3DError* error);
/** Release source and geometry ownership. NULL accepted. */
void dust3d_sourced_mesh_destroy(Dust3DSourcedMesh* mesh);
/** Borrowed geometry, valid until sourced owner destruction. Never destroy this view.
 * May be passed to dust3d_mesh_create_indexed to obtain an independent indexed owner.
 * NULL for NULL owner. Corner i corresponds to expanded vertex i and indexed index i.
 */
const Dust3DMesh* dust3d_sourced_mesh_geometry(const Dust3DSourcedMesh* mesh);
/** Borrowed arrays; valid until owner destruction. NULL for NULL/empty owner. */
const Dust3DSourceCorner* dust3d_sourced_mesh_corners(const Dust3DSourcedMesh* mesh);
const Dust3DSourceInfluence* dust3d_sourced_mesh_influences(const Dust3DSourcedMesh* mesh);
/** Array/identity counts; zero for NULL. */
size_t dust3d_sourced_mesh_corner_count(const Dust3DSourcedMesh* mesh);
size_t dust3d_sourced_mesh_influence_count(const Dust3DSourcedMesh* mesh);
size_t dust3d_sourced_mesh_identity_count(const Dust3DSourcedMesh* mesh);
/** Borrowed original node/part key; empty string for NULL/out-of-range. Never free.
 * All original nodes are listed; aliases are retained but never chosen arbitrarily.
 */
const char* dust3d_sourced_mesh_node_id(const Dust3DSourcedMesh* mesh, size_t identity_index);
const char* dust3d_sourced_mesh_part_id(const Dust3DSourcedMesh* mesh, size_t identity_index);
/** Logical source payload bytes charged to the configured budget; zero for NULL. */
size_t dust3d_sourced_mesh_payload_bytes(const Dust3DSourcedMesh* mesh);

/** Independent geometry/UV metadata owner. Release with dust3d_uv_mesh_destroy. */
typedef struct Dust3DUvMesh Dust3DUvMesh;
#define DUST3D_DEFAULT_UV_PAYLOAD_BYTES 67108864
#define DUST3D_MAX_UV_PAYLOAD_BYTES 268435456

/** Component association, not a guarantee of unique Boolean surface ownership. */
typedef enum Dust3DUvComponentKind {
    DUST3D_UV_UNKNOWN = 0,
    DUST3D_UV_COMPONENT = 1,
    DUST3D_UV_AMBIGUOUS = 2
} Dust3DUvComponentKind;

/** Caller-resolved image dimensions, no pixels. image_id is a NUL-terminated
 * 36/38-character engine identity in this fixed buffer; dimensions are 1..8192.
 * Descriptors are borrowed only during load. Duplicate engine identities reject.
 */
typedef struct Dust3DUvImage {
    char image_id[39];
    size_t width;
    size_t height;
} Dust3DUvImage;

/** Required source-matched options. struct_size equals sizeof(Dust3DUvOptions).
 * Zero budget selects 64 MiB, maximum 256 MiB. Charges retained atlas elements,
 * C metadata arrays and original component strings; excludes geometry, lookup
 * workspace, container capacity and allocator overhead. Not a process memory cap.
 * texture_size: zero selects 4096, otherwise 1..8192. images/image_count supply
 * at most 10000 unique resolved image descriptors; nonzero count needs an array.
 */
typedef struct Dust3DUvOptions {
    size_t struct_size;
    size_t maximum_payload_bytes;
    size_t texture_size;
    const Dust3DUvImage* images;
    size_t image_count;
} Dust3DUvOptions;

/** UVs in actual exported corner order, aligned with three expanded vertices.
 * known is 1 for an applicable chart, 0 for missing mapping (zero UVs).
 * component_index references original keys only for COMPONENT, otherwise SIZE_MAX.
 * UV mapping and source association are independent; known does not prove ownership.
 */
typedef struct Dust3DUvTriangle {
    double uv[3][2];
    uint8_t known;
    Dust3DUvComponentKind component_kind;
    size_t component_index;
} Dust3DUvTriangle;

/** Normalized chart rectangle and RGBA modulation; flipped indicates packing rotation.
 * image_id is empty for solid/gradient charts; gradient records reference chart_index.
 * Component identity semantics match Dust3DUvTriangle. Colors are normalized values
 * in the document's source encoding; this API performs no color-space conversion.
 */
typedef struct Dust3DUvChart {
    double left;
    double top;
    double width;
    double height;
    double color[4];
    uint8_t flipped;
    Dust3DUvComponentKind component_kind;
    size_t component_index;
    char image_id[39];
} Dust3DUvChart;

/** Horizontal seam gradient descriptor, not baked pixels. */
typedef struct Dust3DUvGradient {
    size_t chart_index;
    double large_color[4];
    double small_color[4];
    size_t resolution;
} Dust3DUvGradient;

/** Generate independently owned geometry, atlas and original component keys.
 * Only float-retained geometry triangles are exported in UV order. Missing charts
 * remain explicit. Original opaque spelling/case is preserved; aliases are AMBIGUOUS,
 * generated identities absent from original membership are UNKNOWN. Conflicting
 * visual definitions for one engine identity reject rather than choosing an alias.
 * Generated colors accept strict #RRGGBB/#AARRGGBB; other nonempty encodings and
 * unresolved image dimensions return UNSUPPORTED_ASSET. No decoding/baking occurs.
 * @param bytes Complete archive bytes, borrowed during this serialized call.
 * @param size Byte count, subject to normal 256 MiB document limit.
 * @param options Required validated options, borrowed only during load.
 * @param error Optional initialized diagnostic; invalid options INVALID_DOCUMENT,
 * quota/allocation LIMIT_EXCEEDED, missing visuals UNSUPPORTED_ASSET, normal load
 * and atlas packing failures otherwise. Never throws across C. Ordinary load is unchanged.
 * @return Owner or NULL. All views expire on destruction; copy before release.
 * @code
 * Dust3DUvOptions options = { sizeof(Dust3DUvOptions), 0, 0, NULL, 0 };
 * Dust3DUvMesh* owner = dust3d_uv_mesh_load(bytes, size, &options, &error);
 * if (owner != NULL) {
 *     const Dust3DUvTriangle* triangles = dust3d_uv_mesh_triangles(owner);
 *     // Copy triangles and inspect known before sampling a texture.
 *     dust3d_uv_mesh_destroy(owner);
 * }
 * @endcode
 */
Dust3DUvMesh* dust3d_uv_mesh_load(const uint8_t* bytes, size_t size, const Dust3DUvOptions* options, Dust3DError* error);
/** Release this owner and its borrowed geometry. NULL accepted. */
void dust3d_uv_mesh_destroy(Dust3DUvMesh* mesh);
/** Borrowed geometry. Never destroy this view; create an independent indexed copy
 * with dust3d_mesh_create_indexed. Corner 3*t+c matches triangle[t].uv[c].
 * NULL for NULL owner. Existing indexed sharing uses geometry attributes only;
 * UV seams must be included when constructing a future textured indexed mesh.
 */
const Dust3DMesh* dust3d_uv_mesh_geometry(const Dust3DUvMesh* mesh);
/** Borrowed arrays, NULL for NULL/empty owner; valid until owner destruction. */
const Dust3DUvTriangle* dust3d_uv_mesh_triangles(const Dust3DUvMesh* mesh);
const Dust3DUvChart* dust3d_uv_mesh_charts(const Dust3DUvMesh* mesh);
const Dust3DUvGradient* dust3d_uv_mesh_gradients(const Dust3DUvMesh* mesh);
/** Array counts, zero for NULL. */
size_t dust3d_uv_mesh_triangle_count(const Dust3DUvMesh* mesh);
size_t dust3d_uv_mesh_chart_count(const Dust3DUvMesh* mesh);
size_t dust3d_uv_mesh_gradient_count(const Dust3DUvMesh* mesh);
size_t dust3d_uv_mesh_component_count(const Dust3DUvMesh* mesh);
/** Original component key, empty for NULL/out-of-range. Borrowed; never free. */
const char* dust3d_uv_mesh_component_id(const Dust3DUvMesh* mesh, size_t index);
/** Charged logical metadata payload bytes, zero for NULL. */
size_t dust3d_uv_mesh_payload_bytes(const Dust3DUvMesh* mesh);
/** Inherited packed texture scale, zero for NULL/no charts. */
double dust3d_uv_mesh_texture_size(const Dust3DUvMesh* mesh);

/** Mutable generation cache owner. Destroy only when no calls are using it. */
typedef struct Dust3DGenerationSession Dust3DGenerationSession;

/** Integer literals keep these constants available to C and Swift importers (64/256 MiB). */
#define DUST3D_DEFAULT_CACHE_PAYLOAD_BYTES 67108864
#define DUST3D_MAX_CACHE_PAYLOAD_BYTES 268435456

typedef enum Dust3DCacheOutcome {
    DUST3D_CACHE_EMPTY = 0,
    DUST3D_CACHE_DISABLED = 1,
    DUST3D_CACHE_RETAINED = 2,
    DUST3D_CACHE_BYPASSED = 3,
    DUST3D_CACHE_RESET_AFTER_FAILURE = 4
} Dust3DCacheOutcome;

/** Per-call work and retained object/value/buffer payload, excluding allocator overhead,
 * temporary generation workspace and caller-owned output. Cache failures are independent
 * of the primary generation diagnostic. Source-matched prototype ABI; no binary ABI guarantee.
 */
typedef struct Dust3DGenerationStats {
    size_t maximum_cache_payload_bytes;
    size_t retained_payload_bytes;
    size_t reused_components;
    size_t rebuilt_components;
    size_t rebuilt_parts;
    Dust3DCacheOutcome cache_outcome;
    Dust3DStatus cache_status;
    char cache_message[512];
} Dust3DGenerationStats;

/** Create a bounded session. Zero disables retention; values above MAX fail with LIMIT_EXCEEDED.
 * @param maximum_cache_payload_bytes Owned retained payload limit, not process memory.
 * @param error Optional diagnostic output, reset on every call.
 * @return An owner or NULL on allocation/argument failure. Never throws.
 */
Dust3DGenerationSession* dust3d_generation_session_create(size_t maximum_cache_payload_bytes, Dust3DError* error);
/** Release all owned cache state. NULL is accepted; concurrent destruction/use is forbidden. */
void dust3d_generation_session_destroy(Dust3DGenerationSession* session);
/** Generate from borrowed complete archive bytes. All legacy/session generation is serialized.
 * @param session Valid session owner; NULL reports INVALID_DOCUMENT.
 * @param bytes Archive bytes, borrowed only during this call.
 * @param size Archive byte count; the ordinary 256 MiB input limit applies.
 * @param error Optional primary diagnostic output, reset on every call.
 * @return Independent owning mesh, unaffected by later loads/reset/destruction, or NULL.
 * NO_GEOMETRY is a successful empty result and may retain cache state. Other primary
 * failures clear partial cache state. Cache-only failures fall back to fresh generation
 * and preserve their cause in stats. Never throws across the C boundary.
 */
Dust3DMesh* dust3d_generation_session_load(Dust3DGenerationSession* session, const uint8_t* bytes, size_t size, Dust3DError* error);
/** Generate source hints using the session's bounded component caches.
 * @param session Valid cache owner; NULL reports INVALID_DOCUMENT.
 * @param bytes Complete archive bytes, borrowed only during the serialized call.
 * @param size Archive size; the ordinary input limit applies.
 * @param options Required source options; source/cache budgets are independent.
 * @param error Optional primary diagnostic, initialized on entry.
 * @return Independent sourced owner or NULL with the ordinary source-load status.
 * Invalid options preserve prior session cache/statistics. After valid options,
 * source allocation/budget failures fail this request and clear partial cache;
 * cache-only failures still return valid sourced geometry with separate stats.
 * NO_GEOMETRY remains successful emptiness and may retain cache. All source arrays
 * describe current original document keys, not retained previous output metadata.
 * Never throws. Ownership/accessor rules match dust3d_sourced_mesh_load.
 * @code
 * Dust3DSourceOptions options = { sizeof(Dust3DSourceOptions), 0 };
 * Dust3DSourcedMesh* owner = dust3d_generation_session_load_sourced(session, bytes, size, &options, &error);
 * dust3d_sourced_mesh_destroy(owner); // NULL accepted; independent of session.
 * @endcode
 */
Dust3DSourcedMesh* dust3d_generation_session_load_sourced(Dust3DGenerationSession* session, const uint8_t* bytes, size_t size, const Dust3DSourceOptions* options, Dust3DError* error);

/** Release retained state and clear per-call metrics; keep the configured limit.
 * @param session Valid session owner.
 * @param error Optional diagnostic output.
 * @return OK, or INVALID_DOCUMENT for NULL; unexpected lock failures report GENERATION_FAILED.
 */
Dust3DStatus dust3d_generation_session_reset(Dust3DGenerationSession* session, Dust3DError* error);
/** Copy stats under the shared engine lock. Invalid/short outputs remain untouched.
 * @param session Valid session owner.
 * @param output Writable stats storage.
 * @param output_capacity Available bytes; at least sizeof(Dust3DGenerationStats).
 * @param error Optional diagnostic output.
 * @return OK, INVALID_DOCUMENT for NULL arguments, LIMIT_EXCEEDED for short storage,
 * or GENERATION_FAILED for an unexpected lock failure. Never throws.
 * @code
 * Dust3DGenerationSession* session = dust3d_generation_session_create(DUST3D_DEFAULT_CACHE_PAYLOAD_BYTES, NULL);
 * Dust3DGenerationStats stats;
 * dust3d_generation_session_get_stats(session, &stats, sizeof(stats), NULL);
 * dust3d_generation_session_destroy(session);
 * @endcode
 */
Dust3DStatus dust3d_generation_session_get_stats(const Dust3DGenerationSession* session, Dust3DGenerationStats* output, size_t output_capacity, Dust3DError* error);

/**
 * Generate a mesh from a complete .ds3 container. Bytes are borrowed only during this call.
 * Calls are internally serialized. Never throws across the C boundary.
 * Returns an owning handle for nonempty geometry, or NULL and a descriptive diagnostic.
 * Zero-area triangles at exported float precision are omitted after validation.
 * If all generated triangles collapse at that precision, DUST3D_STATUS_GENERATION_FAILED is returned.
 * DUST3D_STATUS_NO_GEOMETRY means generation succeeded without triangles; other non-OK statuses are failures.
 * Maximum input size: 256 MiB. Required embedded GLB models use the bounded
 * single-mesh decoder and a 64 MiB aggregate decoded-owner payload limit.
 * Geometry previews disclose unapplied GLB materials/textures/transparency through
 * dust3d_mesh_warning. Legacy UV/baked-mesh APIs still reject imported models;
 * source-aware baking is a separate opt-in owner.
 * Missing, malformed or ambiguous required model assets fail the primary load;
 * unreferenced model assets are preserved as opaque input and are not decoded.
 */
Dust3DMesh* dust3d_mesh_load(const uint8_t* bytes, size_t size, Dust3DError* error);

/** Same preview load with optional cooperative cancellation at phase boundaries.
 * @param bytes Complete document bytes, borrowed until return.
 * @param size Document byte count, subject to the ordinary preview limit.
 * @param cancellation Optional borrowed token; keep alive until this call and concurrent token operations return.
 * @param error Optional diagnostic, set to CANCELLED when cancellation is observed.
 * @return An owning mesh on success or NULL with no partial mesh.
 * Cancellation is checked around serialized admission, document read, and generation.
 * It does not interrupt a lock wait or an inherited synchronous phase in progress.
 */
Dust3DMesh* dust3d_mesh_load_with_cancellation(const uint8_t* bytes, size_t size,
    const Dust3DCancellationToken* cancellation, Dust3DError* error);

typedef struct Dust3DComponentPreview Dust3DComponentPreview;

typedef struct Dust3DComponentPreviewVertex {
    double position[3];
    double color[4];
    float metalness;
    float roughness;
} Dust3DComponentPreviewVertex;

typedef struct Dust3DComponentPreviewTriangle {
    uint32_t indices[3];
    double uv[3][2];
    uint8_t has_uv;
} Dust3DComponentPreviewTriangle;

typedef struct Dust3DComponentPreviewPoint {
    double x;
    double y;
} Dust3DComponentPreviewPoint;

/**
 * Generate one authored component's preview. component_id is the exact, NUL-free
 * archive identity with explicit byte length. A result owns raw generator-space
 * mesh data or a Cut Face outline. The combined scene may have no triangles.
 * Referenced imported GLB geometry uses the ordinary native import path.
 *
 * maximum_output_bytes limits the retained result's logical bytes, including
 * metadata. Zero selects 16 MiB, and requests above 64 MiB fail. The optional
 * cancellation token is borrowed until this call returns. Returns NULL and a
 * typed error for invalid, unavailable, over-budget, or cancelled requests.
 * For example, load an authored group by its exact ID and inspect its triangles.
 */
Dust3DComponentPreview* dust3d_component_preview_load(const uint8_t* bytes, size_t size,
    const char* component_id, size_t component_id_length, size_t maximum_output_bytes,
    const Dust3DCancellationToken* cancellation, Dust3DError* error);

typedef struct Dust3DComponentPreviewBatch Dust3DComponentPreviewBatch;
typedef struct Dust3DComponentPreviewID {
    const char* bytes;
    size_t length;
} Dust3DComponentPreviewID;

/**
 * Generate a document once and return up to 256 requested component previews
 * in input order under one shared logical quota (zero selects 16 MiB).
 * IDs and archive bytes are borrowed for the call. Invalid or duplicate IDs,
 * cancellation and quota failures reject the whole batch with a typed error.
 * A valid component with no generated preview retains its slot as NULL.
 * For example, request the visible sidebar rows and inspect slots by index.
 */
Dust3DComponentPreviewBatch* dust3d_component_preview_batch_load(const uint8_t* bytes, size_t size,
    const Dust3DComponentPreviewID* ids, size_t count, size_t maximum_output_bytes,
    const Dust3DCancellationToken* cancellation, Dust3DError* error);
/**
 * Return the document root in slot zero, followed by up to 255 authored IDs.
 * The root is generated with the same snapshot and shares the batch quota.
 * An empty root retains its slot as NULL. For a root-only batch, pass NULL and
 * zero for ids and count. Other input and ownership rules match the authored batch API.
 */
Dust3DComponentPreviewBatch* dust3d_component_preview_batch_load_with_root(const uint8_t* bytes, size_t size,
    const Dust3DComponentPreviewID* ids, size_t count, size_t maximum_output_bytes,
    const Dust3DCancellationToken* cancellation, Dust3DError* error);
/** Release the batch and all of its previews. NULL is accepted. */
void dust3d_component_preview_batch_destroy(Dust3DComponentPreviewBatch* batch);
/** Return the number of slots, or zero for NULL. */
size_t dust3d_component_preview_batch_count(const Dust3DComponentPreviewBatch* batch);
/** Borrow a preview until batch destruction. Empty and out-of-range slots return NULL. */
const Dust3DComponentPreview* dust3d_component_preview_batch_at(const Dust3DComponentPreviewBatch* batch, size_t index);

/** Release the result and invalidate its borrowed arrays and metadata. */
void dust3d_component_preview_destroy(Dust3DComponentPreview* preview);
/** Return the logical output quota charge, or zero for NULL. Allocator overhead is excluded. */
size_t dust3d_component_preview_retained_payload_bytes(const Dust3DComponentPreview* preview);
/** Array pointers are borrowed until destroy. Empty arrays have zero count. */
const Dust3DComponentPreviewVertex* dust3d_component_preview_vertices(const Dust3DComponentPreview* preview);
size_t dust3d_component_preview_vertex_count(const Dust3DComponentPreview* preview);
const Dust3DComponentPreviewTriangle* dust3d_component_preview_triangles(const Dust3DComponentPreview* preview);
size_t dust3d_component_preview_triangle_count(const Dust3DComponentPreview* preview);
const Dust3DComponentPreviewPoint* dust3d_component_preview_cut_face(const Dust3DComponentPreview* preview);
size_t dust3d_component_preview_cut_face_count(const Dust3DComponentPreview* preview);
/** Borrowed archive texture reference and read warning. Absent strings are empty. */
const char* dust3d_component_preview_color_image_id(const Dust3DComponentPreview* preview);
const char* dust3d_component_preview_warning(const Dust3DComponentPreview* preview);

/** Release an owning handle. NULL is accepted. */
void dust3d_mesh_destroy(Dust3DMesh* mesh);

/** Borrowed expanded triangle vertices with positive area at exported float precision.
 * Valid until mesh destruction. NULL for a NULL handle.
 */
const Dust3DVertex* dust3d_mesh_vertices(const Dust3DMesh* mesh);

/** Number of expanded vertices (a multiple of three). Zero for a NULL handle. */
size_t dust3d_mesh_vertex_count(const Dust3DMesh* mesh);

/** Number of source nodes and parts. Zero for a NULL handle. */
size_t dust3d_mesh_node_count(const Dust3DMesh* mesh);
size_t dust3d_mesh_part_count(const Dust3DMesh* mesh);

/** Borrowed compatibility warning, or an empty string. Valid until mesh destruction. */
const char* dust3d_mesh_warning(const Dust3DMesh* mesh);

/**
 * Create an independently owned indexed copy of a validated expanded mesh.
 * The source is borrowed only during this call and may be destroyed afterward.
 * Complete finite position/normal/color values define vertex sharing, preserving seams.
 * maximum_bytes limits exported vertex/index payload bytes; zero selects 256 MiB.
 * Source storage, temporary lookup memory and allocator overhead are outside this payload budget.
 * Returns an owner or NULL with a diagnostic; NULL error is accepted. Never throws.
 * INVALID_DOCUMENT rejects a NULL source; LIMIT_EXCEEDED reports insufficient budget.
 * GENERATION_FAILED reports nonfinite source attributes or unexpected conversion failure.
 * @param mesh Valid expanded owner, borrowed for this call.
 * @param maximum_bytes Exported payload budget in bytes; zero uses 256 MiB.
 * @param error Optional diagnostic output, reset on every call.
 * @return An independent owner on success, otherwise NULL with a descriptive diagnostic.
 * @code
 * Dust3DIndexedMesh* indexed = dust3d_mesh_create_indexed(source, 0, &error);
 * if (indexed != NULL) {
 *     const uint32_t* indices = dust3d_indexed_mesh_indices(indexed);
 *     // Read buffers while indexed remains alive.
 *     dust3d_indexed_mesh_destroy(indexed);
 * }
 * @endcode
 */
Dust3DIndexedMesh* dust3d_mesh_create_indexed(const Dust3DMesh* mesh, size_t maximum_bytes, Dust3DError* error);

/** Release independent indexed storage. NULL is accepted. */
void dust3d_indexed_mesh_destroy(Dust3DIndexedMesh* mesh);

/** Borrowed unique full-attribute vertices, valid until indexed owner destruction; NULL for NULL owner. */
const Dust3DVertex* dust3d_indexed_mesh_vertices(const Dust3DIndexedMesh* mesh);

/** Unique vertex count; zero for NULL owner. */
size_t dust3d_indexed_mesh_vertex_count(const Dust3DIndexedMesh* mesh);

/** Borrowed UInt32 triangle indices, valid until indexed owner destruction; NULL for NULL owner. */
const uint32_t* dust3d_indexed_mesh_indices(const Dust3DIndexedMesh* mesh);

/** Index count, a multiple of three equal to the source expanded count; zero for NULL owner. */
size_t dust3d_indexed_mesh_index_count(const Dust3DIndexedMesh* mesh);

/** Copied source node/part counts; zero for NULL owner. */
size_t dust3d_indexed_mesh_node_count(const Dust3DIndexedMesh* mesh);
size_t dust3d_indexed_mesh_part_count(const Dust3DIndexedMesh* mesh);

/** Borrowed copied compatibility warning, valid until indexed destruction; empty for NULL owner. */
const char* dust3d_indexed_mesh_warning(const Dust3DIndexedMesh* mesh);

/** Independently owned baked output; release only with dust3d_baked_mesh_destroy. */
typedef struct Dust3DBakedMesh Dust3DBakedMesh;

/** Borrowed decoded straight-alpha RGBA8 image, valid throughout the synchronous
 * load. image_id must terminate within 39 bytes and resolve to a non-null UUID.
 * Dimensions are 1..8192; row_stride includes padding and byte_count bounds every
 * readable row. No decoding, color conversion or ownership transfer occurs.
 */
typedef struct Dust3DBakeImage {
    char image_id[39];
    size_t width;
    size_t height;
    size_t row_stride;
    size_t byte_count;
    const uint8_t* pixels;
} Dust3DBakeImage;

/** Sized opt-in bake options. Zero dimensions select atlas/color 4096, normal 2048,
 * material 1024. Explicit dimensions are 1..8192. Zero UV quota selects the existing
 * UV default; zero bake quota selects 256 MiB. Both quotas have a 256 MiB hard maximum.
 * Bake quota counts final map bytes and exported tangent records; temporary C++
 * tangent storage has an additional independent 256 MiB baker output ceiling.
 * Workspace, input buffers, allocator overhead and geometry are excluded.
 * maximum_spatial_grid_entries defaults to 1000000; hard maximum 16000000.
 * At most 10000 image descriptors may be borrowed. Cancellation token lifetime
 * follows its API contract. Generation only observes phase boundaries; there is
 * no whole-call cancellation latency guarantee.
 */
typedef struct Dust3DBakeOptions {
    size_t struct_size;
    size_t maximum_uv_payload_bytes;
    size_t maximum_bake_payload_bytes;
    size_t atlas_texture_size;
    size_t color_size;
    size_t normal_size;
    size_t material_size;
    size_t maximum_spatial_grid_entries;
    const Dust3DBakeImage* images;
    size_t image_count;
    const Dust3DCancellationToken* cancellation;
} Dust3DBakeOptions;

typedef enum Dust3DTextureMap {
    DUST3D_TEXTURE_COLOR = 0,
    DUST3D_TEXTURE_NORMAL = 1,
    DUST3D_TEXTURE_METALLIC = 2,
    DUST3D_TEXTURE_ROUGHNESS = 3,
    DUST3D_TEXTURE_EMISSIVE = 4
} Dust3DTextureMap;

/** Borrowed tightly packed straight-alpha RGBA8 bytes. Color/emission retain
 * source encoding; normal/metallic/roughness are linear data. Valid until baked
 * owner destruction. Absent maps and invalid requests return an all-zero value.
 */
typedef struct Dust3DTextureView {
    size_t width;
    size_t height;
    size_t row_stride;
    size_t byte_count;
    const uint8_t* pixels;
} Dust3DTextureView;

/** One tangent frame per exported triangle, aligned with the borrowed UV mesh.
 * known=0 marks unavailable/degenerate UVs; never infer validity from zero values.
 */
typedef struct Dust3DTextureTangent {
    float direction[3];
    float handedness;
    uint8_t known;
} Dust3DTextureTangent;

/** Generate and bake without retaining generated Object/Snapshot state.
 * @param bytes Complete archive, borrowed during this serialized call.
 * @param size Archive size; ordinary input and geometry limits apply.
 * @param options Required correctly sized options; all referenced inputs borrowed.
 * @param error Optional diagnostic initialized on entry; original causes preserved.
 * @return Independent owner or NULL. INVALID_DOCUMENT for invalid options/views,
 * UNSUPPORTED_ASSET for unresolved/conflicting visual inputs, LIMIT_EXCEEDED for
 * quotas/allocation, CANCELLED for observed cancellation, normal load errors otherwise.
 * Never throws. No partial owner escapes; input pixels are never retained.
 * Example: Dust3DBakeOptions options = {0}; options.struct_size = sizeof(options);
 * Dust3DBakedMesh* result = dust3d_baked_mesh_load(bytes, size, &options, &error);
 */
Dust3DBakedMesh* dust3d_baked_mesh_load(const uint8_t* bytes, size_t size, const Dust3DBakeOptions* options, Dust3DError* error);
/** Release baked output and all borrowed views. NULL accepted. */
void dust3d_baked_mesh_destroy(Dust3DBakedMesh* mesh);
/** Borrowed UV/geometry owner; never destroy separately. NULL for NULL owner. */
const Dust3DUvMesh* dust3d_baked_mesh_uvs(const Dust3DBakedMesh* mesh);
/** Borrowed map view; map is a Dust3DTextureMap constant transported as uint32_t
 * so unknown foreign selector values can be rejected without C++ enum undefined
 * behavior. Zero for NULL owner, unknown selector or absent optional map. */
Dust3DTextureView dust3d_baked_mesh_texture(const Dust3DBakedMesh* mesh, uint32_t map);
/** Borrowed aligned tangents, valid until owner destruction; NULL for NULL owner. */
const Dust3DTextureTangent* dust3d_baked_mesh_tangents(const Dust3DBakedMesh* mesh);
/** Number of exported triangle tangent records; zero for NULL owner. */
size_t dust3d_baked_mesh_tangent_count(const Dust3DBakedMesh* mesh);
/** Final map/tangent logical bytes, excluding independent UV and geometry storage;
 * zero for NULL owner. Does not establish a process memory cap.
 */
size_t dust3d_baked_mesh_payload_bytes(const Dust3DBakedMesh* mesh);

/** Opt-in smaller texture levels. Initialize both struct sizes.
 * maximum_levels includes the base; zero selects 14, and values above 14 fail.
 */
typedef struct Dust3DBakeMipOptions {
    size_t struct_size;
    Dust3DBakeOptions bake;
    size_t maximum_levels;
} Dust3DBakeMipOptions;

/** Like baked_mesh_load, with owned smaller levels whose charts stay isolated.
 * Charts are spaced wider than in a base-only bake, so UVs differ between the two.
 * The bake quota and payload_bytes include every level. Each map that exists has
 * the same number of levels. There may be fewer than requested, or only the base.
 * Errors use the same status mapping. Destroy with baked_mesh_destroy.
 */
Dust3DBakedMesh* dust3d_baked_mesh_load_with_mips(const uint8_t* bytes, size_t size, const Dust3DBakeMipOptions* options, Dust3DError* error);
/** Clamp atlas sampling to this level; zero for base-only owners and NULL. */
double dust3d_baked_mesh_maximum_sampling_lod(const Dust3DBakedMesh* mesh);
/** Number of retained levels, including base; zero for absent/invalid maps or NULL. */
size_t dust3d_baked_mesh_texture_level_count(const Dust3DBakedMesh* mesh, uint32_t map);
/** Borrowed RGBA view valid until owner destruction; level zero aliases texture().
 * Returns an empty view for NULL, absent maps, or an out-of-range level. */
Dust3DTextureView dust3d_baked_mesh_texture_level(const Dust3DBakedMesh* mesh, uint32_t map, size_t level);

/** Independently owned source-aware bake; destroy with its matching function. */
typedef struct Dust3DSourceBakedMesh Dust3DSourceBakedMesh;
/** Caller-decoded sRGB straight RGBA8 for one exact material model_id.
 * Identity bytes and image storage are borrowed only during load. Length is 1..128,
 * excludes NUL, and embedded NULs reject. Decode the matching imported material's
 * encoded image; the core validates storage but cannot verify decoder correspondence.
 */
typedef struct Dust3DModelBakeImage {
    const char* model_id;
    size_t model_id_length;
    Dust3DTextureView image;
} Dust3DModelBakeImage;
/** Source-matched options; both struct_size fields must match their types.
 * legacy supplies procedural decoded images, dimensions, cancellation and independent
 * procedural workspace quotas. Zero sampler/atlas quotas select 64 MiB, output 256 MiB;
 * hard maximum for each is 256 MiB. Output charges retained geometry, surface catalogs,
 * maps, roots and triangle capacities, excluding allocator and temporary workspace.
 * Sampler quota sums copied sampler/mip payloads; lookup workspace is excluded.
 * Zero chart/work limits select 50000/250000000; hard maxima 100000/1000000000.
 * Up to 10000 model images may be borrowed. Every used textured model must resolve.
 * No whole-call time/RSS/cancellation-latency guarantee is made.
 */
typedef struct Dust3DSourceBakeOptions {
    size_t struct_size;
    Dust3DBakeOptions legacy;
    const Dust3DModelBakeImage* model_images;
    size_t model_image_count;
    size_t maximum_sampler_payload_bytes;
    size_t maximum_atlas_payload_bytes;
    size_t maximum_output_payload_bytes;
    size_t maximum_chart_count;
    size_t maximum_raster_samples;
} Dust3DSourceBakeOptions;

/** Opt-in mip baking. Initialize both nested option sizes as for base baking.
 * maximum_levels includes level zero; zero selects 14, and values above 14 fail.
 * The baker stops earlier when chart isolation cannot be preserved.
 */
typedef struct Dust3DSourceBakeMipOptions {
    size_t struct_size;
    Dust3DSourceBakeOptions source;
    size_t maximum_levels;
} Dust3DSourceBakeMipOptions;

/** Like source_baked_mesh_load, with owned isolated mip levels. Errors use the
 * same status mapping. Destroy the returned owner with source_baked_mesh_destroy.
 */
Dust3DSourceBakedMesh* dust3d_source_baked_mesh_load_with_mips(const uint8_t* bytes, size_t size, const Dust3DSourceBakeMipOptions* options, Dust3DError* error);
/** Number of retained levels, including base; zero for absent/invalid maps or NULL. */
size_t dust3d_source_baked_mesh_texture_level_count(const Dust3DSourceBakedMesh* mesh, uint32_t map);
/** Borrowed RGBA view valid until owner destruction; level zero aliases texture().
 * Returns an empty view for NULL, absent maps, or an out-of-range level.
 */
Dust3DTextureView dust3d_source_baked_mesh_texture_level(const Dust3DSourceBakedMesh* mesh, uint32_t map, size_t level);

/** Final float-retained triangle order; uv is packed, not authored. Indices refer
 * to this owner's exact catalogs; SIZE_MAX means unknown. Unknown mapping/policy
 * stays explicit. Tangents use top-down image V. Color maps already include source
 * factors; known mapped geometry has neutral vertex color to avoid double modulation.
 */
typedef struct Dust3DSourceBakedTriangle {
    double uv[3][2];
    uint8_t uv_known;
    uint8_t policy_known;
    Dust3DImportedAlphaMode alpha_mode;
    double alpha_cutoff;
    uint8_t is_double_sided;
    size_t model_index;
    size_t component_index;
    Dust3DTextureTangent tangent;
} Dust3DSourceBakedTriangle;
/** Serialized opt-in source-aware bake. Existing loaders retain their contracts.
 * @param bytes Complete archive bytes, borrowed throughout this synchronous call.
 * @param size Readable byte count, subject to existing document limits.
 * @param options Required source-matched options and borrowed decoded views.
 * @param error Optional initialized diagnostic; original failure causes are preserved.
 * @return Independent owner on success, NULL on failure.
 * Inputs are borrowed for the call only; no caller storage survives in the owner.
 * INVALID_DOCUMENT covers malformed options/storage, UNSUPPORTED_ASSET unresolved
 * visuals, LIMIT_EXCEEDED quotas/resolution, CANCELLED cooperative cancellation;
 * other parse/generation failures retain their original cause. Never throws into C.
 * Returns NULL on failure. Image decoding remains the caller's responsibility.
 * This base-only loader returns maximum_sampling_lod zero. For isolated additional
 * levels use load_with_mips and honor its returned sampling cap.
 */
Dust3DSourceBakedMesh* dust3d_source_baked_mesh_load(const uint8_t* bytes, size_t size, const Dust3DSourceBakeOptions* options, Dust3DError* error);
/** NULL accepted. All borrowed views below expire on owner destruction. */
void dust3d_source_baked_mesh_destroy(Dust3DSourceBakedMesh* mesh);
/** Borrowed geometry; never destroy separately. NULL for NULL owner. */
const Dust3DMesh* dust3d_source_baked_mesh_geometry(const Dust3DSourceBakedMesh* mesh);
/** Borrowed aligned records, NULL for NULL/empty owner. */
const Dust3DSourceBakedTriangle* dust3d_source_baked_mesh_triangles(const Dust3DSourceBakedMesh* mesh);
/** Counts and logical retained bytes; zero for NULL owner. */
size_t dust3d_source_baked_mesh_triangle_count(const Dust3DSourceBakedMesh* mesh);
size_t dust3d_source_baked_mesh_model_count(const Dust3DSourceBakedMesh* mesh);
size_t dust3d_source_baked_mesh_component_count(const Dust3DSourceBakedMesh* mesh);
size_t dust3d_source_baked_mesh_payload_bytes(const Dust3DSourceBakedMesh* mesh);
/** Borrowed exact identity, empty for NULL/out-of-range; never free. */
const char* dust3d_source_baked_mesh_model_id(const Dust3DSourceBakedMesh* mesh, size_t index);
const char* dust3d_source_baked_mesh_component_id(const Dust3DSourceBakedMesh* mesh, size_t index);
/** Membership classification; UNKNOWN for NULL/out-of-range. */
Dust3DSurfaceComponentKind dust3d_source_baked_mesh_component_kind(const Dust3DSourceBakedMesh* mesh, size_t index);
/** Borrowed packed RGBA8, same map selectors/encoding as the legacy bake API.
 * Zero value for NULL, absent normal or invalid selector. */
Dust3DTextureView dust3d_source_baked_mesh_texture(const Dust3DSourceBakedMesh* mesh, uint32_t map);
/** Output LOD clamp, currently zero (also for NULL). Source-image LOD is independent. */
double dust3d_source_baked_mesh_maximum_sampling_lod(const Dust3DSourceBakedMesh* mesh);

/** Immutable static FBX bytes. No C++ storage crosses this boundary. */
typedef struct Dust3DFbxExport Dust3DFbxExport;
#define DUST3D_FBX_EXPORT_GEOMETRY 0
#define DUST3D_FBX_EXPORT_BAKED 1
/** Source-matched prototype options; struct_size must equal sizeof this structure.
 * mode is GEOMETRY or BAKED. Geometry excludes materials/rig/animation; baked uses
 * one complete procedural atlas. GEOMETRY supports imported GLB geometry under
 * the default import limits and retains omission warnings; no materials are exported.
 * BAKED rejects imported GLB assets before decoding; no silent mode downgrade.
 * Geometry quota: zero64MiB/max256MiB. PNG capacity quota: zero64MiB/max64MiB.
 * Output quota: zero64MiB/max256MiB, counting handle, complete FBX byte capacity
 * and parser warning. These independent budgets exclude source, generator,
 * scene-node/compressor workspace, allocator costs and total operation RSS/time.
 * bake is required/sized only in BAKED mode; its decoded image views are borrowed
 * for this call. bake.cancellation must be NULL or equal cancellation. One outer
 * token governs the call; geometry mode ignores bake. No hard cancellation
 * latency guarantee: inherited generation, PNG and scene encoding have phases.
 */
typedef struct Dust3DFbxExportOptions {
    size_t struct_size;
    uint32_t mode;
    size_t maximum_geometry_payload_bytes;
    size_t maximum_png_payload_bytes;
    size_t maximum_output_payload_bytes;
    const Dust3DCancellationToken* cancellation;
    Dust3DBakeOptions bake;
} Dust3DFbxExportOptions;
/** Serialize archive generation and static FBX encoding under the engine lock.
 * @param bytes Complete readable archive, borrowed until return.
 * @param size Archive byte count; existing archive bounds apply.
 * @param options Required sized options and optional borrowed decoded pixels/token.
 * @param error Optional initialized status/cause. Never throws into C.
 * @return Independent immutable handle, NULL on error/cancellation; no partial bytes.
 * Typed parser/bake/UV/limit causes survive; bad_alloc maps to LIMIT_EXCEEDED.
 * No files, rig, animation, source-aware imported materials or app adoption.
 * Example: zero options, set struct_size, load; copy bytes/count; destroy.
 */
Dust3DFbxExport* dust3d_fbx_export_load(const uint8_t* bytes, size_t size, const Dust3DFbxExportOptions* options, Dust3DError* error);
/** Same export contract, with opt-in premultiplied RGBA8 bake images.
 * @param premultiplied_indices Borrowed strictly increasing indices into
 * options->bake.images, valid until return. NULL allowed for zero count.
 * Listed images contain source-encoded premultiplied RGBA8, suitable for
 * retaining a 16-bit source's premultiplication before reducing to 8 bits.
 * Other images remain straight RGBA8. Listed readable rows total at most
 * 256 MiB and must satisfy RGB <= alpha. Geometry mode requires zero count.
 * @param premultiplied_count Number of listed indices.
 * @return Independent immutable FBX or NULL with error, as in the original API.
 */
Dust3DFbxExport* dust3d_fbx_export_load_with_premultiplied_images(const uint8_t* bytes, size_t size,
    const Dust3DFbxExportOptions* options, const size_t* premultiplied_indices, size_t premultiplied_count, Dust3DError* error);
/** Release all storage. NULL is accepted. */
void dust3d_fbx_export_destroy(Dust3DFbxExport* output);
/** Borrowed bytes until destroy; copy before releasing. NULL for NULL/empty owner. */
const uint8_t* dust3d_fbx_export_bytes(const Dust3DFbxExport* output);
/** Final byte count / logical retained payload; zero for NULL. */
size_t dust3d_fbx_export_byte_count(const Dust3DFbxExport* output);
size_t dust3d_fbx_export_payload_bytes(const Dust3DFbxExport* output);
/** Borrowed parser diagnostic until destroy; empty string for NULL. Never free. */
const char* dust3d_fbx_export_warning(const Dust3DFbxExport* output);

/** Independent immutable original-double OBJ geometry; copy borrowed views before destroy. */
typedef struct Dust3DObjExport Dust3DObjExport;
/** Sized options. Output quota includes owner, warning and actual byte capacity;
 * zero selects64MiB, maximum256MiB. Excludes generation workspace/allocator overhead.
 * cancellation is borrowed until return; cooperative checks have no hard latency guarantee.
 */
typedef struct Dust3DObjExportOptions {
    size_t struct_size;
    size_t maximum_output_payload_bytes;
    const Dust3DCancellationToken* cancellation;
} Dust3DObjExportOptions;
/** Generate original procedural and supported imported geometry and encode OBJ v/f polygons.
 * @param bytes Complete readable archive borrowed until return.
 * @param size Archive byte count; existing archive bounds apply.
 * @param options Required correctly sized options, borrowed until return.
 * @param error Optional initialized typed status and original cause; no exceptions cross C.
 * @return Independent owned handle, NULL on error/cancellation. No partial output.
 * Preserves original double positions and triangle/quad indices; no float preview,
 * normals, UVs, materials, rig, animation or files. Supported GLB imports retain shared source indices.
 * Example: zero options, set struct_size, load, copy bytes/count, destroy.
 */
Dust3DObjExport* dust3d_obj_export_load(const uint8_t* bytes, size_t size, const Dust3DObjExportOptions* options, Dust3DError* error);
/** Release owned storage. NULL accepted. */
void dust3d_obj_export_destroy(Dust3DObjExport* output);
/** Borrow bytes until destroy; NULL for NULL owner. Never free separately. */
const uint8_t* dust3d_obj_export_bytes(const Dust3DObjExport* output);
/** Byte count; zero for NULL. */
size_t dust3d_obj_export_byte_count(const Dust3DObjExport* output);
/** Logical retained owner/warning/byte capacity; zero for NULL. */
size_t dust3d_obj_export_payload_bytes(const Dust3DObjExport* output);
/** Borrow parser diagnostic until destroy; empty string for NULL. */
const char* dust3d_obj_export_warning(const Dust3DObjExport* output);

typedef struct Dust3DGlbExport Dust3DGlbExport;
/** Logical output quota includes the owner and retained buffer capacities.
 * Zero selects 64 MiB. Maximum 256 MiB. Excludes generation and encoder workspace.
 */
typedef struct Dust3DGlbExportOptions {
    size_t struct_size;
    size_t maximum_output_payload_bytes;
    const Dust3DCancellationToken* cancellation;
} Dust3DGlbExportOptions;
/** Generate original static procedural triangles and encode an owned GLB container.
 * Imports, authored rigs and bone assignments, clips, textures, surface effects,
 * nondefault material channels and non-solid hollow thickness reject.
 * Procedural sRGB colors are encoded as linear GLB RGB with unchanged alpha.
 * Mixed UV coverage uses the UV origin for unmapped corners.
 * Valid exports with more than 250,000 expanded positions exceed the Core import vertex limit.
 * @param bytes Complete readable archive borrowed until return.
 * @param size Archive byte count, at most 64 MiB.
 * @param options Required correctly sized options, borrowed until return.
 * @param error Optional initialized typed status and original cause; no exceptions cross C.
 * @return Independent owned handle, NULL on error/cancellation. No partial output.
 * Encodes float positions, optional corner attributes, and equipment part metadata.
 * This entry point writes no textures; see dust3d_glb_export_load_textured.
 * Cancellation is cooperative at phase boundaries, geometry batches and JSON writes.
 * Engine lock acquisition, parsing, generation and final container copying run to completion.
 * Example: zero options, set struct_size, load, copy bytes/count, destroy.
 */
Dust3DGlbExport* dust3d_glb_export_load(const uint8_t* bytes, size_t size, const Dust3DGlbExportOptions* options, Dust3DError* error);
/** Sized options for a textured static GLB.
 * PNG quota: zero selects 64 MiB, maximum 64 MiB, minimum 57 bytes, shared by every map.
 * Output quota follows Dust3DGlbExportOptions and includes the embedded PNG files.
 * bake is required and sized; its decoded image views are borrowed until return.
 * bake.cancellation must be NULL or equal cancellation.
 * premultiplied_indices lists strictly increasing indices into bake.images that hold
 * premultiplied RGBA8, as in dust3d_fbx_export_load_with_premultiplied_images.
 */
typedef struct Dust3DTexturedGlbExportOptions {
    size_t struct_size;
    size_t maximum_png_payload_bytes;
    size_t maximum_output_payload_bytes;
    const Dust3DCancellationToken* cancellation;
    Dust3DBakeOptions bake;
    const size_t* premultiplied_indices;
    size_t premultiplied_count;
} Dust3DTexturedGlbExportOptions;
/** Generate procedural triangles and encode them with their baked atlas as embedded PNG textures.
 * Writes one material: a color map, and normal, metallic-roughness and emissive maps when
 * the document has them. Color images, patterns, folds, material values and hollow parts are
 * supported. Imported models and authored rigs reject with UNSUPPORTED_ASSET. Without a rig,
 * bone assignments, garment bindings and animation declarations have no effect and are not written.
 * The material blends only when an authored color is translucent; transparency inside an
 * image stays in the color map but the material remains opaque.
 * @param bytes Complete readable archive, borrowed until return.
 * @param size Archive byte count, at most 64 MiB.
 * @param options Required correctly sized options, borrowed until return.
 * @param error Optional initialized typed status and original cause; no exceptions cross C.
 * @return Independent owned handle, NULL on error/cancellation. No partial output.
 * Example: zero options, set struct_size and bake.struct_size, load, copy bytes/count, destroy.
 */
Dust3DGlbExport* dust3d_glb_export_load_textured(const uint8_t* bytes, size_t size, const Dust3DTexturedGlbExportOptions* options, Dust3DError* error);
/** Sized options for a textured export that includes imported GLB models.
 * bake is required and sized, with one decoded image for each textured model. Its views are
 * borrowed until return, and bake.legacy.cancellation must be NULL or equal cancellation.
 * Geometry quota (FBX only) and output quota: zero selects 64 MiB, maximum 256 MiB.
 * PNG quota: zero selects 64 MiB, maximum 64 MiB, minimum 57 bytes, shared by every map.
 */
typedef struct Dust3DSourceTexturedExportOptions {
    size_t struct_size;
    size_t maximum_geometry_payload_bytes;
    size_t maximum_png_payload_bytes;
    size_t maximum_output_payload_bytes;
    const Dust3DCancellationToken* cancellation;
    Dust3DSourceBakeOptions bake;
} Dust3DSourceTexturedExportOptions;
/** Like load_textured, and also accepts imported models.
 * Each model's base color texture, factors and vertex colors are baked into the shared atlas.
 * Triangles with different alpha or side settings get their own material over the same maps.
 * Parts of an imported file that the importer leaves out are named in the warning.
 * Authored rigs reject with UNSUPPORTED_ASSET, and a textured model without a decoded image rejects.
 */
Dust3DGlbExport* dust3d_glb_export_load_source_textured(const uint8_t* bytes, size_t size, const Dust3DSourceTexturedExportOptions* options, Dust3DError* error);
/** FBX form of the same export, with the single material and map set of the baked FBX mode.
 * FBX materials hold no alpha cutoff or side setting, so those settings are not written. A rig is left out.
 */
Dust3DFbxExport* dust3d_fbx_export_load_source_textured(const uint8_t* bytes, size_t size, const Dust3DSourceTexturedExportOptions* options, Dust3DError* error);
/** Release owned storage. NULL accepted. */
void dust3d_glb_export_destroy(Dust3DGlbExport* output);
/** Borrow bytes until destroy; NULL for NULL owner. Never free separately. */
const uint8_t* dust3d_glb_export_bytes(const Dust3DGlbExport* output);
/** Byte count; zero for NULL. */
size_t dust3d_glb_export_byte_count(const Dust3DGlbExport* output);
/** Logical retained owner/warning/byte capacity; zero for NULL. */
size_t dust3d_glb_export_payload_bytes(const Dust3DGlbExport* output);
/** Borrow the export warning until destroy; empty string for NULL. */
const char* dust3d_glb_export_warning(const Dust3DGlbExport* output);

/** Independent immutable copy of inherited animation declarations; destroy with the matching function.
 * No rig, mesh, pose, animation or sound generator is invoked by this API.
 * Keep the owner alive for every borrowed read; finish readers before destroying it.
 */
typedef struct Dust3DAnimationCatalog Dust3DAnimationCatalog;

/** Borrowed clip identity/timing/default-count view, valid until its catalog is destroyed.
 * Strings are exact engine-declared UTF-8 identities. Time is seconds; sample_count is a declaration,
 * not a promise that native sampling/playback has passed acceptance. loops/is_legacy_alias are 0/1.
 */
typedef struct Dust3DAnimationClipInfo {
    const char* type;
    const char* rig;
    const char* generator;
    double duration_seconds;
    size_t sample_count;
    int loops;
    int is_legacy_alias;
    size_t parameter_count;
} Dust3DAnimationClipInfo;

/** Borrowed default override, not an editor parameter schema/range or evaluated value. */
typedef struct Dust3DAnimationParameterInfo {
    const char* name;
    double value;
} Dust3DAnimationParameterInfo;

/** Common reference timing widget metadata, copied by value with no owner lifetime. */
typedef struct Dust3DAnimationTimingDefinition {
    double minimum_duration_seconds;
    double maximum_duration_seconds;
    int duration_decimal_places;
    double duration_step_seconds;
    int minimum_frame_count;
    int maximum_frame_count;
    int frame_count_step;
} Dust3DAnimationTimingDefinition;
/** Validated scalar edit; no frame allocation or animation evaluation is implied. */
typedef struct Dust3DAnimationTiming {
    double duration_seconds;
    int frame_count;
} Dust3DAnimationTiming;
/** Copy common limits to output. Returns 1 on success, 0 for NULL output. No allocation or exceptions. */
int dust3d_animation_timing_definition(Dust3DAnimationTimingDefinition* output);
/** Validate an explicit timing edit, preserving duration precision. Returns 1 on success.
 * Finite/range/integral checks precede the integer cast. On failure returns 0, clears
 * non-NULL output and sets optional error (INVALID_DOCUMENT for input errors),
 * retaining the original cause. Success clears prior errors. Exceptions never cross C.
 * Does not validate/rewrite stored documents, generate frames, or apply display rounding.
 * Example: dust3d_animation_timing_check(1.125, 2, &output, &error).
 */
int dust3d_animation_timing_check(double duration_seconds, double frame_count, Dust3DAnimationTiming* output, Dust3DError* error);

/** Borrowed ordered dynamic-control descriptor, valid until its catalog owner is destroyed.
 * Nominal default and discrete slider projection are distinct. Forward conversion is
 * index / slider_divisor * parameter_multiplier; inverse truncates toward zero.
 * This is not evaluated animation data or the separate common timing/audio widget schema.
 */
typedef struct Dust3DAnimationControlInfo {
    const char* name;
    const char* display_name;
    int default_slider_value;
    int minimum_slider_value;
    int maximum_slider_value;
    double default_parameter_value;
    double slider_divisor;
    double parameter_multiplier;
} Dust3DAnimationControlInfo;

/** Copy the fixed inherited catalog under the shared engine lock; no document input is accepted.
 * Returns NULL on construction failure. Optional error is cleared first and retains the original cause.
 * Allocation errors report LIMIT_EXCEEDED; other construction errors report GENERATION_FAILED.
 * Example: load(&error), clip_at(owner, 0, &info), copy fields, destroy(owner).
 */
Dust3DAnimationCatalog* dust3d_animation_catalog_load(Dust3DError* error);
/** Fixed reference surface-name count; zero for NULL. Metadata only, no sound synthesis. */
size_t dust3d_animation_catalog_surface_material_count(const Dust3DAnimationCatalog* catalog);
/** Borrow exact stored surface name in reference UI order until catalog destruction.
 * NULL owner/out-of-range returns NULL. Copy before release. Does not normalize unknown document names.
 */
const char* dust3d_animation_catalog_surface_material_name(const Dust3DAnimationCatalog* catalog, size_t index);
/** Owned mono 44.1 kHz PCM16 RIFF/WAV bytes for explicit sound events. */
typedef struct Dust3DSoundWav Dust3DSoundWav;
enum {
    DUST3D_SOUND_IMPACT = 0,
    DUST3D_SOUND_UNDERWATER = 1,
    DUST3D_SOUND_WHOOSH = 2
};
typedef struct Dust3DSoundEvent {
    float time_seconds;
    float intensity;
    float whoosh_duration_seconds;
    uint32_t kind;
} Dust3DSoundEvent;
/** Render at most 128 timed events using the zero-based animation catalog surface order.
 * The caller owns the input array. No archive, animation evaluator or playback is used.
 * Returns NULL on failure and writes the original diagnostic when error is supplied.
 */
Dust3DSoundWav* dust3d_sound_wav_create(const Dust3DSoundEvent* events, size_t count,
    float duration_seconds, size_t surface_index, Dust3DError* error);
void dust3d_sound_wav_destroy(Dust3DSoundWav* wav);
/** Borrow the immutable bytes until the owner is destroyed. NULL returns NULL/zero. */
const uint8_t* dust3d_sound_wav_bytes(const Dust3DSoundWav* wav);
size_t dust3d_sound_wav_size(const Dust3DSoundWav* wav);

/** Release all owned catalog storage; NULL is harmless. */
void dust3d_animation_catalog_destroy(Dust3DAnimationCatalog* catalog);
/** Number of lexicographically ordered type records, including legacy aliases; zero for NULL. */
size_t dust3d_animation_catalog_clip_count(const Dust3DAnimationCatalog* catalog);
/** Copy a borrowed record view. Returns 1 on success; invalid owner/index/output returns 0.
 * Non-NULL output is cleared before rejection. All strings expire with the owner.
 */
int dust3d_animation_catalog_clip_at(const Dust3DAnimationCatalog* catalog, size_t index, Dust3DAnimationClipInfo* output);
/** Copy one lexicographically ordered default override. Same rejection/clearing/lifetime rules as clip_at. */
int dust3d_animation_catalog_parameter_at(const Dust3DAnimationCatalog* catalog, size_t clip_index, size_t parameter_index, Dust3DAnimationParameterInfo* output);
/** Number of lexicographically ordered known rigs; zero for NULL. */
size_t dust3d_animation_catalog_rig_count(const Dust3DAnimationCatalog* catalog);
/** Borrow exact rig name until destroy; NULL for invalid owner/index. */
const char* dust3d_animation_catalog_rig_name(const Dust3DAnimationCatalog* catalog, size_t rig_index);
/** Number of standard bone names for this rig; zero for invalid owner/index. */
size_t dust3d_animation_catalog_bone_count(const Dust3DAnimationCatalog* catalog, size_t rig_index);
/** Borrow one lexicographically ordered standard bone name until destroy; NULL for invalid indices. */
const char* dust3d_animation_catalog_bone_name(const Dust3DAnimationCatalog* catalog, size_t rig_index, size_t bone_index);

/** Number of source-ordered dynamic controls for this clip; zero for invalid owner/index.
 * Independent of parameter_count, which counts preset overrides rather than control definitions.
 */
size_t dust3d_animation_catalog_control_count(const Dust3DAnimationCatalog* catalog, size_t clip_index);
/** Borrow one control view; return 1 on success. Invalid owner/indices/output return 0 and clear provided output. */
int dust3d_animation_catalog_control_at(const Dust3DAnimationCatalog* catalog, size_t clip_index, size_t control_index, Dust3DAnimationControlInfo* output);
/** Checked index-to-value conversion; no document mutation or generation.
 * Returns 1 and clears optional error on success. Invalid arguments or typed definition/range errors
 * return 0 with INVALID_DOCUMENT and original diagnostic; allocation/other errors use existing status policy.
 * Non-NULL output clears before rejection. Keep owner alive for the complete call.
 */
int dust3d_animation_catalog_control_value(const Dust3DAnimationCatalog* catalog, size_t clip_index, size_t control_index, int slider_value, double* output, Dust3DError* error);
/** Checked finite value-to-index conversion, preserving truncation then widget bounds.
 * Same result/clearing/diagnostic/lifetime rules as control_value; integer representability is checked before cast.
 */
int dust3d_animation_catalog_control_slider(const Dust3DAnimationCatalog* catalog, size_t clip_index, size_t control_index, double parameter_value, int* output, Dust3DError* error);

/** Independent immutable template-only visualization owner. No document/rig/pose
 * generator is invoked. Release with dust3d_rig_template_mesh_destroy. */
typedef struct Dust3DRigTemplateMesh Dust3DRigTemplateMesh;
/** Borrowed input for one source-ordered template bone. Names are exact non-NUL
 * UTF8 (1...1024 bytes); positions/radius must be finite and within1M. Borrow all
 * input spans and cancellation token for the complete create call only. */
typedef struct Dust3DRigTemplateBoneInput {
    const char* name;
    size_t name_length;
    float from_position[3];
    float to_position[3];
    float capsule_radius;
} Dust3DRigTemplateBoneInput;
typedef enum Dust3DRigTemplateVertexRole {
    DUST3D_RIG_TEMPLATE_BONE = 0,
    DUST3D_RIG_TEMPLATE_SELECTED_BONE = 1,
    DUST3D_RIG_TEMPLATE_RING = 2
} Dust3DRigTemplateVertexRole;
/** Consecutive triples form triangles, with reference flat normals. role stores
 * Dust3DRigTemplateVertexRole; bone_index addresses the owner's exact names. */
typedef struct Dust3DRigTemplateDrawVertex {
    float position[3];
    float normal[3];
    uint32_t bone_index;
    uint32_t role;
} Dust3DRigTemplateDrawVertex;
/** Version1 requires exact struct_size and normalize0/1. maximum_vertices bounds
 * expanded draw vertices, maximum_triangles bounds source triangles. Logical
 * retained bytes charge draw records plus owned name bytes including their NUL;
 * exclude container/allocator overhead and temporary generation workspace. */
typedef struct Dust3DRigTemplateOptions {
    uint32_t version;
    uint32_t struct_size;
    double start_radius;
    uint32_t normalize;
    uint32_t reserved;
    size_t maximum_bones;
    size_t maximum_vertices;
    size_t maximum_triangles;
    size_t maximum_output_bytes;
    const char* selected_bone_name;
    size_t selected_bone_name_length;
    const Dust3DCancellationToken* cancellation;
} Dust3DRigTemplateOptions;
/** Returns initialized version1 options: radius.02, normalize1,256bones,
 * 500000draw vertices,200000triangles,32MiB logical retained output. */
Dust3DRigTemplateOptions dust3d_rig_template_default_options(void);
/** Copy borrowed template records and build an independent owner. NULL options
 * uses defaults; NULL bones requires count0. Counts/names/finite values/quotas
 * validate before publication; empty input succeeds with an empty owner. Calls
 * serialize and observe cooperative cancellation before/after generation and
 * during draw copying. Invalid input/limit/cancellation/original generation
 * causes remain typed. Returns NULL on failure, clears optional error on success;
 * no C++ exception or STL ownership crosses this boundary.
 * Example: owner=dust3d_rig_template_mesh_create(bones,count,NULL,&error). */
Dust3DRigTemplateMesh* dust3d_rig_template_mesh_create(const Dust3DRigTemplateBoneInput* bones, size_t count, const Dust3DRigTemplateOptions* options, Dust3DError* error);
/** NULL-safe destruction. No view remains valid after this call. */
void dust3d_rig_template_mesh_destroy(Dust3DRigTemplateMesh* mesh);
/** Expanded draw count; zero for NULL. */
size_t dust3d_rig_template_mesh_vertex_count(const Dust3DRigTemplateMesh* mesh);
/** Borrow immutable draw records until destroy; NULL for NULL/empty owner. */
const Dust3DRigTemplateDrawVertex* dust3d_rig_template_mesh_vertices(const Dust3DRigTemplateMesh* mesh);
/** Exact source-order name count; zero for NULL. */
size_t dust3d_rig_template_mesh_bone_count(const Dust3DRigTemplateMesh* mesh);
/** Borrow exact owned name until destroy. Optional byte_count excludes NUL and
 * clears on NULL/out-of-range; NULL returned for invalid owner/index. */
const char* dust3d_rig_template_mesh_bone_name(const Dust3DRigTemplateMesh* mesh, size_t index, size_t* byte_count);
/** Logical retained output charge described by options; zero for NULL. */
size_t dust3d_rig_template_mesh_output_bytes(const Dust3DRigTemplateMesh* mesh);

/** Owned procedural generated rig. All views below are borrowed until destroy. */
typedef struct Dust3DGeneratedRig Dust3DGeneratedRig;
/** Exact UTF8 spans,1..1024-byte name; empty parent means root. Positions are
 * derived from document assignments, radius recomputed; closing_angle is retained. */
typedef struct Dust3DGeneratedRigBoneInput {
    const char* name;
    size_t name_length;
    const char* parent;
    size_t parent_length;
    float closing_angle;
} Dust3DGeneratedRigBoneInput;
/** Source order, UINT32_MAX root parent. Column-major double matrices act on
 * column vectors; heads/tails share the grounded mesh frame. reserved is zero. */
typedef struct Dust3DGeneratedRigJoint {
    uint32_t parent_index;
    float head_position[3];
    float tail_position[3];
    float capsule_radius;
    float closing_angle;
    uint32_t reserved;
    double rest_world[16];
    double inverse_bind[16];
} Dust3DGeneratedRigJoint;
/** One record per admitted mesh draw corner, same order as mesh vertices.
 * All four slots preserved; unused joint UINT32_MAX has weight0. */
typedef struct Dust3DGeneratedRigWeights {
    uint32_t joints[4];
    float weights[4];
} Dust3DGeneratedRigWeights;
/** Exact version1 size, boolean0/1 and reserved0. Limits must be nonzero.
 * Output quota (<=256MiB) also admits conservative pre-filter draw/map staging;
 * Retained input has its own limit. The private final Object/data stage reuses
 * maximum_output_bytes as a separate temporary quota (not summed with C output).
 * These are not total RSS/time bounds.
 * Other rig stages/allocations/sort do not guarantee fixed cancellation latency. */
typedef struct Dust3DGeneratedRigOptions {
    uint32_t version;
    uint32_t struct_size;
    uint32_t head_has_eyelids;
    uint32_t reserved;
    size_t maximum_bones;
    size_t maximum_original_vertices;
    size_t maximum_draw_vertices;
    size_t maximum_output_bytes;
    size_t maximum_retained_input_bytes;
    const Dust3DCancellationToken* cancellation;
} Dust3DGeneratedRigOptions;
/** Version1:256bones,1M original vertices,15M draw corners,64MiB output/input. */
Dust3DGeneratedRigOptions dust3d_generated_rig_default_options(void);
/** Load procedural archive and derive an independent grounded rig/mesh owner.
 * Borrow archive/type/template/options/token for this call; type is1..1024 UTF8
 * bytes. Templates require unique names/resolved acyclic parents,1..256 bones.
 * Imported model assets reject explicitly (no GLB decode); no UV/export/pose or
 * animation result is promised. Returns NULL with typed cause on failure; clears
 * optional error on success. Exceptions/STL ownership never cross this boundary.
 * Example: rig=dust3d_generated_rig_load(bytes,size,"Biped",5,bones,n,NULL,&error). */
Dust3DGeneratedRig* dust3d_generated_rig_load(const uint8_t* bytes, size_t size, const char* rig_type, size_t rig_type_length,
    const Dust3DGeneratedRigBoneInput* bones, size_t count, const Dust3DGeneratedRigOptions* options, Dust3DError* error);
/** NULL-safe. Invalidates every borrowed view; do not separately destroy mesh. */
void dust3d_generated_rig_destroy(Dust3DGeneratedRig* rig);
/** Borrow grounded mesh, NULL for NULL owner. Do not pass it to mesh_destroy. */
const Dust3DMesh* dust3d_generated_rig_mesh(const Dust3DGeneratedRig* rig);
/** Source-order joint count;0 for NULL. */
size_t dust3d_generated_rig_joint_count(const Dust3DGeneratedRig* rig);
/** Borrow joint array;NULL for NULL/empty. */
const Dust3DGeneratedRigJoint* dust3d_generated_rig_joints(const Dust3DGeneratedRig* rig);
/** Borrow exact owned name; byte_count excludes NUL, clears on invalid index/owner. */
const char* dust3d_generated_rig_joint_name(const Dust3DGeneratedRig* rig, size_t index, size_t* byte_count);
/** Borrow weights, count equals borrowed mesh vertex count;NULL for NULL/empty. */
const Dust3DGeneratedRigWeights* dust3d_generated_rig_weights(const Dust3DGeneratedRig* rig);
/**1 only when optional detection generated eyelids;0 for absent/unrequested/NULL. */
uint32_t dust3d_generated_rig_eyelids_generated(const Dust3DGeneratedRig* rig);
/** Logical retained mesh vertex capacity, weight/joint records, NUL names/warning.
 * Excludes container/allocator overhead and temporary maps/generation work.0 for NULL. */
size_t dust3d_generated_rig_output_bytes(const Dust3DGeneratedRig* rig);

#ifdef __cplusplus
}
#endif

#endif
