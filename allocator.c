#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <sys/mman.h>

#define HEADER_SIZE ( (sizeof(BlockHeader) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT)
#define FOOTER_SIZE ( (sizeof(Footer) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT )



#define ALIGNMENT _Alignof(max_align_t)

#define BLOCK_OVERHEAD (HEADER_SIZE + FOOTER_SIZE)

static unsigned char* heap = NULL;
static size_t heap_size = 0;



typedef struct {
    unsigned char* start;
    size_t size;
} Region;

static Region* regions = NULL;
static size_t region_capacity = 0;
static size_t region_count = 0;

int init_region_table(size_t capacity){
    if (capacity == 0 || regions != NULL)
        return -1;
    if(capacity > SIZE_MAX / sizeof(Region)){
        return -1;
    }
    void* ptr = mmap(
        NULL,
        capacity * sizeof(Region),
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0

    );
    if(ptr == MAP_FAILED){
        perror("mmap");
        return -1;
    }
    regions = ptr;
    region_capacity = capacity;
    return 0;
}

int grow_region_table(void){
    if (regions == NULL)
        return -1;
    if(region_capacity > SIZE_MAX / 2)
        return -1;
    size_t new_region_capacity= region_capacity * 2;
    if(new_region_capacity > SIZE_MAX / sizeof(Region))
        return -1;
    Region* new_regions = mmap(
        NULL,
        new_region_capacity * sizeof(Region),
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0

    );
    if(new_regions == MAP_FAILED){
        perror("Allocation to a new region failed.");
        return -1;
    }
    

    // copy the old table to new location
    memcpy(new_regions, regions, region_capacity * sizeof(Region));

    if(munmap(regions, region_capacity * sizeof(Region)) == -1){
        perror("Failed to release old region table;");

        if(munmap(new_regions, new_region_capacity * sizeof(Region))==-1){
            perror("Failed to release new region table");
        }
        return -1;
    }

    regions = new_regions;
    region_capacity = new_region_capacity;

    return 0;

}

int destroy_region_table(void){
    if (regions == NULL)
        return 0;

    if (region_count != 0)
        return -1;
    if(munmap(regions, region_capacity * sizeof(Region)) == -1){
        perror("Failed to release the region table.");
        return -1;
    }

    printf("Region table space released\n");
    regions = NULL;
    region_capacity = 0;
    region_count = 0;
    return 0;
}

typedef struct {
    int is_free;
    size_t size;
} BlockHeader;

typedef struct{
    size_t size;
} Footer;

size_t align_up(size_t size){
    if(size > SIZE_MAX - (ALIGNMENT - 1))
        return 0;

    return (size + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
}
void write_block(size_t index, size_t size, int is_free){
    // write header
    BlockHeader b;
    b.size = size;
    b.is_free = is_free;
    memcpy(heap+index, &b, sizeof(BlockHeader));

    Footer f;
    f.size = size;
    memcpy(heap+index+HEADER_SIZE+size, &f, sizeof(Footer));
}
int init_heap(size_t capacity) {
    if(heap != NULL){
        return -1;
    }
    capacity = align_up(capacity);

    if(capacity < BLOCK_OVERHEAD + ALIGNMENT){
        return -1;
    }
    void* ptr = mmap(
        NULL,
        capacity,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0
    );

    if(ptr == MAP_FAILED){
        perror("mmap");
        return -1;
    }
    heap = ptr;
    heap_size = capacity;
    printf("Starting virtual address of heap: %p\n", heap);

    write_block(0, heap_size - BLOCK_OVERHEAD, 1);
    return 0;
}

int destroy_heap (){
    if(munmap(heap, heap_size) == -1){
        perror("munmap failed");
        return -1;
    }

    printf("Heap space released, address: %p\n", heap);
    heap = NULL;
    heap_size = 0;
    return 0;
}



void* my_malloc(size_t required_size) {
    required_size = align_up(required_size);
    if(required_size == 0)
        return NULL;
    size_t index = 0;
    while(index < heap_size){
        BlockHeader b;
        memcpy(&b, heap+index, sizeof(BlockHeader));
        if(b.is_free == 0 || b.size < required_size){
            index+= BLOCK_OVERHEAD + b.size;
        }
        else {
            // mark block as allocated
            if(b.size - required_size >= BLOCK_OVERHEAD + ALIGNMENT){
                
                // create new block at index + HEADER_SIZE + Required_size
                write_block(index + BLOCK_OVERHEAD + required_size, b.size - BLOCK_OVERHEAD - required_size, 1);
                write_block(index, required_size, 0);
                
            }
            else write_block(index, b.size, 0);
            return heap + index + HEADER_SIZE;
        }
    }
    return NULL;

}

void my_free(void* ptr) {

    if(ptr == NULL)
        return;
    // merge with right block
    ptr = (unsigned char*) ptr - HEADER_SIZE;
    BlockHeader current;
    memcpy(&current, ptr, sizeof(BlockHeader));

    size_t index = (unsigned char*)ptr - heap;
    size_t right_header_index = index + BLOCK_OVERHEAD + current.size;
    
    size_t new_size = current.size;
    if(right_header_index < heap_size){
        BlockHeader right;
        memcpy(&right, heap+right_header_index, sizeof(BlockHeader));
        if(right.is_free == 1){
            new_size = current.size + BLOCK_OVERHEAD + right.size;
        }

    }

    write_block(index, new_size, 1);
    current.size = new_size;


    // merge to the left
    if(index > 0){

        Footer left_footer;
        void* left_footer_ptr = heap + index - FOOTER_SIZE;
        memcpy(&left_footer, left_footer_ptr, sizeof(Footer));
    
        BlockHeader left_header;
        void* left_header_ptr = heap + index - BLOCK_OVERHEAD - left_footer.size;
        memcpy(&left_header, left_header_ptr, sizeof(BlockHeader));
        if(left_header.is_free == 1){
            size_t new_size = left_footer.size + BLOCK_OVERHEAD + current.size;
            write_block((unsigned char*)left_header_ptr - heap, new_size, 1);
        }
    }
}

void print_heap(){
    size_t index = 0;
    printf("Header  Payload_Size   Footer     Status\n\n");
    size_t total = 0;
    size_t block_count = 0;
    while(index < heap_size){
        if (heap_size - index < BLOCK_OVERHEAD + ALIGNMENT) {
            printf("Corrupted header at offset %zu\n", index);
            return;
        }
        if(index % ALIGNMENT != 0){
            printf("Unaligned payload at offset %zu\n", index);
            return;
        }
        ++block_count;
        BlockHeader b;
        memcpy(&b, heap + index, sizeof(BlockHeader));
        
        if (b.size==0 || b.size > heap_size - index - BLOCK_OVERHEAD) {
            printf("Invalid payload size at offset %zu\n", index);
            return;
        }

        Footer f;
        memcpy(&f, heap + index + b.size + HEADER_SIZE, sizeof(Footer));
        assert(f.size == b.size);
        assert(b.size % ALIGNMENT == 0);
        const char* status = (b.is_free) ? "Free" : "Allocated";
        printf("%-20zu %-20zu %-20zu %s\n" , index, b.size, index+ HEADER_SIZE + b.size, status);
        index += BLOCK_OVERHEAD + b.size;
        total+=b.size;
        
    }
    assert(total + block_count * BLOCK_OVERHEAD == heap_size);
    printf("Total:%-20zu\n\n", total);
}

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

int main(void) {
    test_initialization();
    test_growth();
    test_multiple_growths();
    test_invalid_operations();
    test_state_reset();

    printf("\nAll tests passed!\n");

    return 0;
}