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
        return;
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
    int result = munmap(heap, heap_size);
    if(munmap(heap, heap_size) == -1){
        perror("munmap failed");
        return -1;
    }

    printf("Heap space released, address: %p\n", heap);
    heap = NULL;
    heap_size = 0;
    return 0;
}

/* 
    The regions allocation order could be random
    100 40 400 40000

*/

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

int main() {
    init_heap(4096);

    void* a = my_malloc(1);
    void* b = my_malloc(17);
    void* c = my_malloc(100);

    print_heap();

    assert(a && b && c);

    assert((uintptr_t)a % ALIGNMENT == 0);
    assert((uintptr_t)b % ALIGNMENT == 0);
    assert((uintptr_t)c % ALIGNMENT == 0);
    my_free(a);
    my_free(b);
    my_free(c);
    print_heap();
    destroy_heap();
}