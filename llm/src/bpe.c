#include "bpe.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tensor.h"

#define MAGIC "BPE1"
#define MAX_MERGES (1 << 20)

static int *bytes_to_ids(const unsigned char *text, int len) {
    int *ids = checked_calloc(len, sizeof(int));
    for (int i = 0; i < len; i++) ids[i] = text[i];
    return ids;
}

// Replaces every occurrence of the pair in place and returns the new length
static int apply_merge(int *ids, int len, Merge pair, int new_id) {
    int n = 0;
    for (int i = 0; i < len; n++) {
        if (i < len - 1 && ids[i] == pair.p0 && ids[i + 1] == pair.p1) {
            ids[n] = new_id;
            i += 2;
        } else {
            ids[n] = ids[i++];
        }
    }
    return n;
}

// Replays the merges in learned order: each piece is built from earlier ones
static void build_pieces(Tokenizer *tok) {
    tok->pieces = checked_calloc(tok->vocab_size, sizeof(Piece));
    for (int id = 0; id < tok->vocab_size; id++) {
        Piece *piece = &tok->pieces[id];
        if (id < NUM_BYTES) {
            piece->len = 1;
            piece->bytes = checked_calloc(1, 1);
            piece->bytes[0] = (unsigned char)id;
            continue;
        }
        const Merge merge = tok->merges[id - NUM_BYTES];
        const Piece *left = &tok->pieces[merge.p0];
        const Piece *right = &tok->pieces[merge.p1];
        piece->len = left->len + right->len;
        piece->bytes = checked_calloc(piece->len, 1);
        memcpy(piece->bytes, left->bytes, left->len);
        memcpy(piece->bytes + left->len, right->bytes, right->len);
    }
}

Tokenizer bpe_train(const unsigned char *text, int len, int vocab_size) {
    Tokenizer tok = {0};
    tok.merges = checked_calloc(vocab_size - NUM_BYTES, sizeof(Merge));
    int *ids = bytes_to_ids(text, len);
    // Dense [vocab, vocab] pair counter
    int *counts = checked_calloc((size_t)vocab_size * vocab_size, sizeof(int));

    for (int new_id = NUM_BYTES; new_id < vocab_size; new_id++) {
        for (int i = 0; i < len - 1; i++) {
            counts[(size_t)ids[i] * vocab_size + ids[i + 1]]++;
        }
        // Ties go to the pair that occurs first in the text
        int best_count = 1;
        Merge best = {0};
        for (int i = 0; i < len - 1; i++) {
            const int count = counts[(size_t)ids[i] * vocab_size + ids[i + 1]];
            if (count > best_count) {
                best_count = count;
                best = (Merge){ids[i], ids[i + 1]};
            }
        }
        for (int i = 0; i < len - 1; i++) {
            counts[(size_t)ids[i] * vocab_size + ids[i + 1]] = 0;
        }
        if (best_count < 2) break;
        tok.merges[tok.num_merges++] = best;
        len = apply_merge(ids, len, best, new_id);
    }
    free(counts);
    free(ids);
    tok.vocab_size = NUM_BYTES + tok.num_merges;
    build_pieces(&tok);
    return tok;
}

// Earliest merges first, because later ones are built on top of them
int *bpe_encode(const Tokenizer *tok, const unsigned char *text, int len, int *out_len) {
    int *ids = bytes_to_ids(text, len);
    for (int m = 0; m < tok->num_merges; m++) {
        len = apply_merge(ids, len, tok->merges[m], NUM_BYTES + m);
    }
    *out_len = len;
    return ids;
}

unsigned char *bpe_decode(const Tokenizer *tok, const int *ids, int num_ids, int *out_len) {
    int total = 0;
    for (int i = 0; i < num_ids; i++) total += tok->pieces[ids[i]].len;
    unsigned char *out = checked_calloc((size_t)total + 1, 1);
    int pos = 0;
    for (int i = 0; i < num_ids; i++) {
        const Piece *piece = &tok->pieces[ids[i]];
        memcpy(out + pos, piece->bytes, piece->len);
        pos += piece->len;
    }
    *out_len = total;
    return out;
}

// Format: magic, int32 num_merges, then (p0, p1) as int32 per merge
int bpe_save(const Tokenizer *tok, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    const int32_t count = tok->num_merges;
    int ok = fwrite(MAGIC, 1, 4, f) == 4 && fwrite(&count, sizeof(count), 1, f) == 1;
    for (int i = 0; ok && i < count; i++) {
        const int32_t pair[2] = {tok->merges[i].p0, tok->merges[i].p1};
        ok = fwrite(pair, sizeof(pair), 1, f) == 1;
    }
    return fclose(f) == 0 && ok;
}

int bpe_load(Tokenizer *tok, const char *path) {
    *tok = (Tokenizer){0};
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char magic[4];
    int32_t count = 0;
    int ok = fread(magic, 1, 4, f) == 4 && memcmp(magic, MAGIC, 4) == 0
          && fread(&count, sizeof(count), 1, f) == 1
          && count >= 0 && count <= MAX_MERGES;
    if (ok) tok->merges = checked_calloc(count, sizeof(Merge));
    for (int i = 0; ok && i < count; i++) {
        int32_t pair[2];
        // A merge may only refer to tokens that already exist
        ok = fread(pair, sizeof(pair), 1, f) == 1
          && pair[0] >= 0 && pair[0] < NUM_BYTES + i
          && pair[1] >= 0 && pair[1] < NUM_BYTES + i;
        if (ok) tok->merges[i] = (Merge){pair[0], pair[1]};
    }
    fclose(f);
    if (!ok) {
        bpe_free(tok);
        return 0;
    }
    tok->num_merges = count;
    tok->vocab_size = NUM_BYTES + count;
    build_pieces(tok);
    return 1;
}

void bpe_free(Tokenizer *tok) {
    for (int i = 0; tok->pieces && i < tok->vocab_size; i++) free(tok->pieces[i].bytes);
    free(tok->pieces);
    free(tok->merges);
    *tok = (Tokenizer){0};
}
