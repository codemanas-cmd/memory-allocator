#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>

#define HEAP_SIZE 1024
#define HEADER_SIZE ( (sizeof(BlockHeader) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT)
#define FOOTER_SIZE ( (sizeof(Footer) + ALIGNMENT - 1 ) / ALIGNMENT * ALIGNMENT )

#define ALIGNMENT _Alignof(max_align_t)

#define BLOCK_OVERHEAD (HEADER_SIZE + FOOTER_SIZE)

_Alignas(max_align_t)
static unsigned char heap[HEAP_SIZE];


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
void init_heap() {
    write_block(0, HEAP_SIZE - BLOCK_OVERHEAD, 1);
}


void* my_malloc(size_t required_size) {
    required_size = align_up(required_size);
    if(required_size == 0)
        return NULL;
    size_t index = 0;
    while(index < HEAP_SIZE){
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
    memcpy(&current, ptr, HEADER_SIZE);

    size_t index = (unsigned char*)ptr - heap;
    size_t right_header_index = index + BLOCK_OVERHEAD + current.size;
    
    size_t new_size = current.size;
    if(right_header_index < HEAP_SIZE){
        BlockHeader right;
        memcpy(&right, heap+right_header_index, HEADER_SIZE);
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
        memcpy(&left_header, left_header_ptr, HEADER_SIZE);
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
    while(index < HEAP_SIZE){
        if (HEAP_SIZE - index < BLOCK_OVERHEAD + ALIGNMENT) {
            printf("Corrupted header at offset %zu\n", index);
            return;
        }
        if(index % 16){
            printf("Unaligned payload at offset %zu\n", index);
            return;
        }
        ++block_count;
        BlockHeader b;
        memcpy(&b, heap + index, sizeof(BlockHeader));
        
        if (b.size==0 || b.size > HEAP_SIZE - index - BLOCK_OVERHEAD) {
            printf("Invalid payload size at offset %zu\n", index);
            return;
        }

        Footer f;
        memcpy(&f, heap + index + b.size + HEADER_SIZE, sizeof(Footer));
        assert(f.size == b.size);
        const char* status = (b.is_free) ? "Free" : "Allocated";
        printf("%-20zu %-20zu %-20zu %s\n" , index, b.size, index+ HEADER_SIZE + b.size, status);
        index += BLOCK_OVERHEAD + b.size;
        total+=b.size;
        
    }
    assert(total + block_count * BLOCK_OVERHEAD == HEAP_SIZE);
    printf("Total:%-20zu\n\n", total);
}

int main() {
    init_heap();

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
}