#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include <errno.h>

#define ALIGNMENT _Alignof(max_align_t)

#define BLOCK_OVERHEAD (HEADER_SIZE + FOOTER_SIZE)

#define HEADER_SIZE ( (sizeof(BlockHeader) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT)
#define FOOTER_SIZE ( (sizeof(Footer) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT )
long page_size;



typedef enum {
    ALLOC_OK = 0,

    // Argument and arithmetic errors
    ALLOC_ERR_INVALID_ARGUMENT,
    ALLOC_ERR_OVERFLOW,
    ALLOC_ERR_INVALID_PAGE_SIZE,

    // Allocator lifecycle errors
    ALLOC_ERR_NOT_INITIALIZED,
    ALLOC_ERR_ALREADY_INITIALIZED,

    // Region management errors
    ALLOC_ERR_INVALID_REGION,
    ALLOC_ERR_REGION_INACTIVE,
    ALLOC_ERR_REGION_NOT_FREE,
    ALLOC_ERR_ACTIVE_REGIONS,
    ALLOC_ERR_NO_REGION_SLOT,

    // Operating system errors
    ALLOC_ERR_MMAP_FAILED,
    ALLOC_ERR_MUNMAP_FAILED,
    ALLOC_ERR_CLEANUP_FAILED,

    // Allocation errors (for later use)
    ALLOC_ERR_OUT_OF_MEMORY,
    ALLOC_ERR_INVALID_POINTER,
    ALLOC_ERR_DOUBLE_FREE,
    ALLOC_ERR_CORRUPTED_METADATA,
    ALLOC_ERR_UNALIGNED_ADDRESS

} AllocError;

const char* alloc_strerror(AllocError error) {
    switch (error) {
        case ALLOC_OK:
            return "Success";

        case ALLOC_ERR_INVALID_ARGUMENT:
            return "Invalid argument";
        case ALLOC_ERR_OVERFLOW:
            return "Integer overflow";
        case ALLOC_ERR_INVALID_PAGE_SIZE:
            return "Invalid system page size";

        case ALLOC_ERR_NOT_INITIALIZED:
            return "Allocator not initialized";
        case ALLOC_ERR_ALREADY_INITIALIZED:
            return "Allocator already initialized";

        case ALLOC_ERR_INVALID_REGION:
            return "Region index out of bounds";
        case ALLOC_ERR_REGION_INACTIVE:
            return "Region is inactive";
        case ALLOC_ERR_REGION_NOT_FREE:
            return "Region is not completely free";
        case ALLOC_ERR_ACTIVE_REGIONS:
            return "Active memory regions still exist";
        case ALLOC_ERR_NO_REGION_SLOT:
            return "No vacant region table entry";

        case ALLOC_ERR_MMAP_FAILED:
            return "Memory mapping failed";
        case ALLOC_ERR_MUNMAP_FAILED:
            return "Memory unmapping failed";
        case ALLOC_ERR_CLEANUP_FAILED:
            return "Failed to clean up temporary mapping";

        case ALLOC_ERR_OUT_OF_MEMORY:
            return "Unable to satisfy allocation";
        case ALLOC_ERR_INVALID_POINTER:
            return "Invalid allocation pointer";
        case ALLOC_ERR_DOUBLE_FREE:
            return "Double free detected";
        case ALLOC_ERR_CORRUPTED_METADATA:
            return "Block metadata is corrupted";
        case ALLOC_ERR_UNALIGNED_ADDRESS:
            return "Memory alignment violation";

        default:
            return "Unknown allocator error";
    }
}




typedef struct {
    unsigned char* start;
    size_t size;
} Region;

static Region* regions = NULL;
static size_t region_capacity = 0;
static size_t region_count = 0;

typedef struct {
    int is_free;
    size_t size;
    size_t region_index;
} BlockHeader;

typedef struct{
    size_t size;
} Footer;

size_t align_up(size_t size){
    if(size > SIZE_MAX - (ALIGNMENT - 1))
    return 0;
    
    return (size + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
}
void write_block(size_t region_index, size_t index, size_t size, int is_free){
    // write header
    unsigned char* base = regions[region_index].start;
    BlockHeader b;
    b.size = size;
    b.is_free = is_free;
    b.region_index = region_index;
    memcpy(base+index, &b, sizeof(BlockHeader));
    
    Footer f;
    f.size = size;
    memcpy(base+index+HEADER_SIZE+size, &f, sizeof(Footer));
}

AllocError init_region_table(size_t capacity) {
    if (capacity == 0)
        return ALLOC_ERR_INVALID_ARGUMENT;

    if (regions != NULL)
        return ALLOC_ERR_ALREADY_INITIALIZED;

    if (capacity > SIZE_MAX / sizeof(Region))
        return ALLOC_ERR_OVERFLOW;

    void* ptr = mmap(
        NULL,
        capacity * sizeof(Region),
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0
    );

    if (ptr == MAP_FAILED)
        return ALLOC_ERR_MMAP_FAILED;

    regions = ptr;
    region_capacity = capacity;

    return ALLOC_OK;
}
AllocError grow_region_table(void) {
    if (regions == NULL)
        return ALLOC_ERR_NOT_INITIALIZED;

    if (region_capacity > SIZE_MAX / 2)
        return ALLOC_ERR_OVERFLOW;

    size_t new_region_capacity = region_capacity * 2;

    if (new_region_capacity > SIZE_MAX / sizeof(Region))
        return ALLOC_ERR_OVERFLOW;

    Region* new_regions = mmap(
        NULL,
        new_region_capacity * sizeof(Region),
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0
    );

    if (new_regions == MAP_FAILED)
        return ALLOC_ERR_MMAP_FAILED;

    memcpy(new_regions, regions,
           region_capacity * sizeof(Region));

    if (munmap(regions, region_capacity * sizeof(Region)) == -1) {
        int saved_errno = errno;

        if (munmap(new_regions,
                   new_region_capacity * sizeof(Region)) == -1) {
            return ALLOC_ERR_CLEANUP_FAILED;
        }

        errno = saved_errno;
        return ALLOC_ERR_MUNMAP_FAILED;
    }

    regions = new_regions;
    region_capacity = new_region_capacity;

    return ALLOC_OK;
}
AllocError destroy_region_table(void) {
    if (regions == NULL)
        return ALLOC_OK;

    if (region_count != 0)
        return ALLOC_ERR_ACTIVE_REGIONS;

    if (munmap(regions, region_capacity * sizeof(Region)) == -1)
        return ALLOC_ERR_MUNMAP_FAILED;

    regions = NULL;
    region_capacity = 0;
    region_count = 0;

    return ALLOC_OK;
}
AllocError create_region(size_t required_size, size_t* region_index) {
    if (regions == NULL)
        return ALLOC_ERR_NOT_INITIALIZED;

    if (required_size == 0 || region_index == NULL)
        return ALLOC_ERR_INVALID_ARGUMENT;

    if (page_size <= 0 || (size_t)page_size % ALIGNMENT != 0)
        return ALLOC_ERR_INVALID_PAGE_SIZE;

    if (required_size > SIZE_MAX - BLOCK_OVERHEAD)
        return ALLOC_ERR_OVERFLOW;

    required_size += BLOCK_OVERHEAD;

    required_size = align_up(required_size);

    if (required_size == 0)
        return ALLOC_ERR_OVERFLOW;

    size_t page = (size_t)page_size;

    if (required_size > SIZE_MAX - (page - 1))
        return ALLOC_ERR_OVERFLOW;

    required_size = ((required_size + page - 1) / page) * page;

    size_t start_index = 0;

    if (region_count == region_capacity) {
        start_index = region_capacity;

        AllocError err = grow_region_table();

        if (err != ALLOC_OK)
            return err;
    }

    for (size_t index = start_index; index < region_capacity; ++index) {
        if (regions[index].start == NULL) {

            void* ptr = mmap(
                NULL,
                required_size,
                PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS,
                -1,
                0
            );

            if (ptr == MAP_FAILED)
                return ALLOC_ERR_MMAP_FAILED;

            regions[index].start = ptr;
            regions[index].size = required_size;

            write_block(index, 0,
                        required_size - BLOCK_OVERHEAD, 1);

            ++region_count;
            *region_index = index;

            return ALLOC_OK;
        }
    }

    return ALLOC_ERR_NO_REGION_SLOT;
}

AllocError release_region(size_t region_index) {
    if (regions == NULL)
        return ALLOC_ERR_NOT_INITIALIZED;

    if (region_index >= region_capacity)
        return ALLOC_ERR_INVALID_REGION;

    Region* r = &regions[region_index];

    if (r->start == NULL)
        return ALLOC_ERR_REGION_INACTIVE;

    if (r->size < BLOCK_OVERHEAD + ALIGNMENT)
        return ALLOC_ERR_CORRUPTED_METADATA;

    BlockHeader b;
    memcpy(&b, r->start, sizeof(BlockHeader));

    if (b.region_index != region_index)
        return ALLOC_ERR_CORRUPTED_METADATA;

    if (!b.is_free || b.size != r->size - BLOCK_OVERHEAD)
        return ALLOC_ERR_REGION_NOT_FREE;

    if (munmap(r->start, r->size) == -1)
        return ALLOC_ERR_MUNMAP_FAILED;

    r->start = NULL;
    r->size = 0;

    --region_count;

    return ALLOC_OK;
}

void* find_chunk(size_t region_index, size_t required_size){
    Region* r = &regions[region_index];
    if(r -> start == NULL){
        return NULL;
    }
    unsigned char* start = r -> start;
    size_t offset = 0;
    while(offset < r -> size){
        BlockHeader b;
        memcpy(&b, &start[offset], sizeof(BlockHeader));
        size_t payload_size = b.size;
        if(b.is_free == 0 || payload_size < required_size){
            offset+=BLOCK_OVERHEAD + payload_size;
            continue;
        }

        // we can split
        
        size_t rem_size = payload_size - required_size;
        if(rem_size >= BLOCK_OVERHEAD + ALIGNMENT){
            // we can split
            write_block(region_index, offset, required_size, 0);
            write_block(region_index, offset+BLOCK_OVERHEAD+required_size, payload_size - required_size - BLOCK_OVERHEAD, 1);

        }
        else{
            // allocate whole block
            write_block(region_index, offset, payload_size, 0);
        }
        return &start[offset+HEADER_SIZE];
            
    }
    return NULL;
}

void* my_malloc(size_t required_size) {
    required_size = align_up(required_size);
    if(required_size == 0)
        return NULL;

    for(size_t index = 0; index < region_capacity; ++index){
        void* ptr = find_chunk(index, required_size);
        if(ptr != NULL)
            return ptr;
        
    }

    // we need to create a new region
    size_t region_index;
    AllocError err = create_region(required_size, &region_index);
    if(err != ALLOC_OK){
        fprintf(stderr, "Create region: %s\n", alloc_strerror(err));
        return NULL;
    }

    return find_chunk(region_index, required_size);
}

void my_free(void* ptr) {

    if(ptr == NULL)
        return;
    // merge with right block
    ptr = (unsigned char*) ptr - HEADER_SIZE;
    BlockHeader current;
    memcpy(&current, ptr, sizeof(BlockHeader));
    size_t region_index = current.region_index;
    Region* r = &regions[region_index];
    size_t index = (unsigned char*)ptr - r -> start;
    size_t right_header_index = index + BLOCK_OVERHEAD + current.size;
    
    size_t new_size = current.size;
    if(right_header_index < r -> size){
        BlockHeader right;
        memcpy(&right, r -> start + right_header_index, sizeof(BlockHeader));
        if(right.is_free == 1){
            new_size = current.size + BLOCK_OVERHEAD + right.size;
        }

    }


    // merge to the left
    if(index > 0){

        Footer left_footer;
        void* left_footer_ptr = r -> start + index - FOOTER_SIZE;
        memcpy(&left_footer, left_footer_ptr, sizeof(Footer));
    
        BlockHeader left_header;
        void* left_header_ptr = r -> start + index - BLOCK_OVERHEAD - left_footer.size;
        memcpy(&left_header, left_header_ptr, sizeof(BlockHeader));
        if(left_header.is_free == 1){
            new_size += left_footer.size + BLOCK_OVERHEAD;
            index -= BLOCK_OVERHEAD + left_footer.size;
        }
    }
    
    write_block(region_index,index, new_size, 1);

    if(index == 0 && new_size == r -> size - BLOCK_OVERHEAD){
        AllocError err = release_region(region_index);
        if (err != ALLOC_OK) {
            fprintf(stderr, "Release region: %s\n",
                alloc_strerror(err));
        }
    }
}

// void print_heap(){
//     size_t index = 0;
//     printf("Header  Payload_Size   Footer     Status\n\n");
//     size_t total = 0;
//     size_t block_count = 0;
//     while(index < heap_size){
//         if (heap_size - index < BLOCK_OVERHEAD + ALIGNMENT) {
//             printf("Corrupted header at offset %zu\n", index);
//             return;
//         }
//         if(index % ALIGNMENT != 0){
//             printf("Unaligned payload at offset %zu\n", index);
//             return;
//         }
//         ++block_count;
//         BlockHeader b;
//         memcpy(&b, heap + index, sizeof(BlockHeader));
        
//         if (b.size==0 || b.size > heap_size - index - BLOCK_OVERHEAD) {
//             printf("Invalid payload size at offset %zu\n", index);
//             return;
//         }

//         Footer f;
//         memcpy(&f, heap + index + b.size + HEADER_SIZE, sizeof(Footer));
//         assert(f.size == b.size);
//         assert(b.size % ALIGNMENT == 0);
//         const char* status = (b.is_free) ? "Free" : "Allocated";
//         printf("%-20zu %-20zu %-20zu %s\n" , index, b.size, index+ HEADER_SIZE + b.size, status);
//         index += BLOCK_OVERHEAD + b.size;
//         total+=b.size;
        
//     }
//     assert(total + block_count * BLOCK_OVERHEAD == heap_size);
//     printf("Total:%-20zu\n\n", total);
// }

void test_initialization(void) {
    assert(init_region_table(4) == 0);
    assert(regions != NULL);
    assert(region_capacity == 4);
    assert(region_count == 0);

    for (size_t i = 0; i < region_capacity; i++) {
        assert(regions[i].start == NULL);
        assert(regions[i].size == 0);
    }

    assert(destroy_region_table() == 0);
}

void test_growth(void) {
    assert(init_region_table(2) == 0);

    regions[0].size = 4096;
    regions[1].size = 8192;

    assert(grow_region_table() == 0);
    assert(region_capacity == 4);

    // Existing entries must be preserved
    assert(regions[0].size == 4096);
    assert(regions[1].size == 8192);

    // Newly available entries must be empty
    assert(regions[2].start == NULL);
    assert(regions[2].size == 0);
    assert(regions[3].start == NULL);
    assert(regions[3].size == 0);

    assert(destroy_region_table() == 0);
}

void test_multiple_growths(void) {
    assert(init_region_table(1) == 0);

    regions[0].size = 4096;

    for (int i = 0; i < 10; i++) {
        size_t old_capacity = region_capacity;

        assert(grow_region_table() == 0);
        assert(region_capacity == old_capacity * 2);
        assert(regions[0].size == 4096);
    }

    assert(region_capacity == 1024);
    assert(destroy_region_table() == 0);
}

void test_invalid_operations(void) {
    assert(init_region_table(0) == -1);
    assert(init_region_table(SIZE_MAX) == -1);
    assert(grow_region_table() == -1);

    assert(init_region_table(4) == 0);

    // Repeated initialization
    assert(init_region_table(8) == -1);
    assert(region_capacity == 4);

    // Cannot destroy table with active regions
    region_count = 1;
    assert(destroy_region_table() == -1);

    region_count = 0;
    assert(destroy_region_table() == 0);

    // Repeated destruction
    assert(destroy_region_table() == 0);
}

void test_state_reset(void) {
    assert(init_region_table(16) == 0);
    assert(destroy_region_table() == 0);

    assert(regions == NULL);
    assert(region_capacity == 0);
    assert(region_count == 0);

    assert(init_region_table(32) == 0);
    assert(region_capacity == 32);
    assert(destroy_region_table() == 0);
}

void test_create_and_destroy_region(){
    // create a region of 1 Byte
    // expected size = 4096 bytes
    assert(init_region_table(256) == 0);
    size_t index;
    AllocError err = create_region(1, &index);
    // printf("%s\n", alloc_strerror(err));
    assert(err == 0);
    assert(regions[index].start != NULL);
    assert(regions[index].size == page_size);

    // check if first block of the region has size page_size - block_overhead
    BlockHeader b;
    memcpy(&b, regions[index].start, sizeof(BlockHeader));
    assert(b.size+BLOCK_OVERHEAD == page_size);

    assert(create_region(0, &index) == ALLOC_ERR_INVALID_ARGUMENT);
    assert(create_region(SIZE_MAX, &index) == ALLOC_ERR_OVERFLOW);

    // create another region
    assert(create_region(5000, &index) == 0);
    assert(index==1);

    // released 0th region
    err = release_region(0);
    printf("%s\n", alloc_strerror(err));
    assert(err == 0);
    // create another region
    assert(create_region(10000, &index)==0);
    assert(index == 0);
    
}
void test_multi_region_allocation(void) {
    AllocError err = init_region_table(2);
    printf("%s\n", alloc_strerror(err));
    assert(err == 0);

    void* a = my_malloc(3000);
    assert(a != NULL);
    assert(region_count == 1);

    void* b = my_malloc(500);
    assert(b != NULL);
    assert(region_count == 1);

    void* c = my_malloc(2000);
    assert(c != NULL);
    assert(region_count == 2);

    void* d = my_malloc(10000);
    assert(d != NULL);
    assert(region_count == 3);
    assert(region_capacity == 4);

    assert((uintptr_t)a % ALIGNMENT == 0);
    assert((uintptr_t)b % ALIGNMENT == 0);
    assert((uintptr_t)c % ALIGNMENT == 0);
    assert((uintptr_t)d % ALIGNMENT == 0);

    // Verify payloads remain writable after table expansion
    memset(a, 1, 3000);
    memset(b, 2, 500);
    memset(c, 3, 2000);
    memset(d, 4, 10000);

    assert(my_malloc(0) == NULL);
    assert(my_malloc(SIZE_MAX) == NULL);

    printf("Multi-region allocation tests passed!\n");
}
void test_region_release(void) {
    assert(init_region_table(2) == ALLOC_OK);

    void* a = my_malloc(100);
    void* b = my_malloc(200);

    assert(a != NULL);
    assert(b != NULL);
    assert(region_count == 1);

    my_free(a);
    assert(region_count == 1);

    my_free(b);
    assert(region_count == 0);
    assert(regions[0].start == NULL);
    assert(regions[0].size == 0);

    assert(destroy_region_table() == ALLOC_OK);
}
void test_region_reuse(void) {
    assert(init_region_table(2) == ALLOC_OK);

    void* a = my_malloc(page_size);
    void* b = my_malloc(page_size);

    assert(a != NULL);
    assert(b != NULL);
    assert(region_count == 2);

    my_free(a);

    assert(region_count == 1);
    assert(regions[0].start == NULL);

    void* c = my_malloc(page_size);

    assert(c != NULL);
    assert(region_count == 2);
    assert(region_capacity == 2);
    assert(regions[0].start != NULL);

    my_free(b);
    my_free(c);

    assert(region_count == 0);
    assert(destroy_region_table() == ALLOC_OK);
}
AllocError validate_region(size_t region_index) {
    assert(regions != NULL);
    assert(region_index < region_capacity);
    assert(page_size > 0);

    Region* r = &regions[region_index];

    unsigned char* region_start = r->start;
    size_t region_size = r->size;

    if (region_start == NULL || region_size == 0) {
        assert(region_size == 0 && region_start == NULL);
        return ALLOC_ERR_REGION_INACTIVE;
    }

    // Region-level invariants
    assert(region_size % page_size == 0);
    assert(region_size % ALIGNMENT == 0);
    assert((uintptr_t)region_start % page_size == 0);
    assert((uintptr_t)region_start % ALIGNMENT == 0);

    size_t total_payload_size = 0;
    size_t block_count = 0;
    size_t offset = 0;
    int previous_free = 0;

    while (offset < region_size) {

        // Validate before reading metadata
        assert(region_size - offset >=
               BLOCK_OVERHEAD + ALIGNMENT);

        assert(offset % ALIGNMENT == 0);

        BlockHeader b;
        memcpy(&b, region_start + offset, sizeof(BlockHeader));

        // Header invariants
        assert(b.region_index == region_index);
        assert(b.size >= ALIGNMENT);
        assert(b.size % ALIGNMENT == 0);
        assert(b.is_free == 0 || b.is_free == 1);

        assert(b.size <= region_size - offset - BLOCK_OVERHEAD);

        // Payload alignment
        assert((uintptr_t)(region_start + offset + HEADER_SIZE)
               % ALIGNMENT == 0);

        // No adjacent free blocks
        assert(!previous_free || !b.is_free);

        // Footer consistency
        Footer f;
        memcpy(&f,
               region_start + offset + HEADER_SIZE + b.size,
               sizeof(Footer));

        assert(b.size == f.size);

        previous_free = b.is_free;
        ++block_count;
        total_payload_size += b.size;

        offset += BLOCK_OVERHEAD + b.size;
    }

    // Complete region coverage
    assert(offset == region_size);

    assert(BLOCK_OVERHEAD * block_count +
           total_payload_size == region_size);

    return ALLOC_OK;
}

AllocError validate_heap(void) {

    // Phase 1: Validate region table

    if (regions == NULL || region_capacity == 0) {
        assert(regions == NULL &&
               region_capacity == 0 &&
               region_count == 0);

        return ALLOC_OK;
    }

    assert(page_size > 0);
    assert(region_count <= region_capacity);
    assert(region_capacity <= SIZE_MAX / sizeof(Region));

    size_t active_count = 0;

    for (size_t i = 0; i < region_capacity; ++i) {

        Region* r = &regions[i];

        assert((r->start == NULL) == (r->size == 0));

        if (r->start == NULL)
            continue;

        ++active_count;

        uintptr_t start = (uintptr_t)r->start;

        assert(start % page_size == 0);
        assert(start % ALIGNMENT == 0);

        assert(r->size % page_size == 0);
        assert(r->size % ALIGNMENT == 0);
        assert(r->size >= BLOCK_OVERHEAD + ALIGNMENT);

        // Ensure calculating the end address cannot overflow
        assert(r->size <= UINTPTR_MAX - start);
    }

    assert(active_count == region_count);


    // Phase 2: Detect overlapping regions

    for (size_t i = 0; i < region_capacity; ++i) {

        if (regions[i].start == NULL)
            continue;

        uintptr_t start1 = (uintptr_t)regions[i].start;
        uintptr_t end1 = start1 + regions[i].size;

        for (size_t j = i + 1; j < region_capacity; ++j) {

            if (regions[j].start == NULL)
                continue;

            uintptr_t start2 = (uintptr_t)regions[j].start;
            uintptr_t end2 = start2 + regions[j].size;

            assert(end1 <= start2 || end2 <= start1);
        }
    }


    // Phase 3: Validate individual regions

    for (size_t i = 0; i < region_capacity; ++i) {

        if (regions[i].start == NULL)
            continue;

        AllocError err = validate_region(i);

        if (err != ALLOC_OK)
            return err;
    }

    return ALLOC_OK;
}
int main(void) {
    page_size = sysconf(_SC_PAGESIZE);
    // test_create_and_destroy_region();
    // test_multi_region_allocation();
    // test_region_release();
    // test_region_reuse();
    init_region_table(256);
    size_t index;
    create_region(4096, &index);
    void* a = my_malloc(200);
    void* b = my_malloc(18);
    void* c = my_malloc(22);
    validate_region(index);
    validate_heap();
    my_free(a);
    my_free(b);
    validate_region(index);
    validate_heap();
    my_free(c);
    validate_region(index);
    validate_heap();
    printf("Page size: %zu\n", page_size);
    // test_initialization();
    // test_growth();
    // test_multiple_growths();
    // test_invalid_operations();
    // test_state_reset();

    printf("\nAll tests passed!\n");

    return 0;
}