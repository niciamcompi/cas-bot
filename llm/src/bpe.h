#ifndef BPE_H
#define BPE_H

#define NUM_BYTES 256

// Merge i joins the tokens p0 and p1 into the new token NUM_BYTES + i
typedef struct {
    int p0;
    int p1;
} Merge;

// Raw bytes with explicit length, since a token may contain a zero byte
typedef struct {
    unsigned char *bytes;
    int len;
} Piece;

typedef struct {
    Merge *merges;
    int num_merges;
    int vocab_size;
    Piece *pieces;
} Tokenizer;

Tokenizer bpe_train(const unsigned char *text, int len, int vocab_size);
int *bpe_encode(const Tokenizer *tok, const unsigned char *text, int len, int *out_len);
unsigned char *bpe_decode(const Tokenizer *tok, const int *ids, int num_ids, int *out_len);
int bpe_save(const Tokenizer *tok, const char *path);
int bpe_load(Tokenizer *tok, const char *path);
void bpe_free(Tokenizer *tok);

#endif
