#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>

#define HEAP_SIZE 1024
#define HEADER_SIZE sizeof(BlockHeader)
#define FOOTER_SIZE sizeof(Footer)

#define BLOCK_OVERHEAD (HEADER_SIZE + FOOTER_SIZE)

static unsigned char heap[HEAP_SIZE];


typedef struct {
    int is_free;
    size_t size;
} BlockHeader;

typedef struct{
    size_t size;
} Footer;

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
            if(b.size - required_size > BLOCK_OVERHEAD){
                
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
    int is_free = 1;
    memcpy((unsigned char*)ptr - HEADER_SIZE,&is_free, sizeof(int));
}

void print_heap(){
    size_t index = 0;
    printf("Header  offset Payload_Size   Footer     Status\n\n");
    size_t total = 0;
    size_t block_count = 0;
    while(index < HEAP_SIZE){
        if (HEAP_SIZE - index <= BLOCK_OVERHEAD) {
            printf("Corrupted header at offset %zu\n", index);
            return;
        }
        ++block_count;
        BlockHeader b;
        memcpy(&b, heap+ index, sizeof(BlockHeader));
        Footer f;
        memcpy(&f, heap + index + b.size + HEADER_SIZE, FOOTER_SIZE);
        assert(f.size == b.size);
        if (b.size==0 || b.size > HEAP_SIZE - index - BLOCK_OVERHEAD) {
            printf("Invalid payload size at offset %zu\n", index);
            return;
        }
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

    void* a = my_malloc(100);
    void* b = my_malloc(200);
    void* c = my_malloc(50);

    my_free(b);
    print_heap();
}