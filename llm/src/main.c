#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bpe.h"
#include "model.h"
#include "train.h"

#define VOCAB_SIZE 2048
#define CONTEXT_LENGTH 64
#define EMB_DIM 128
#define N_HEADS 8
#define N_LAYERS 4
#define DROP_RATE 0.0f

#define BATCH_SIZE 2
#define LEARNING_RATE 1e-3f
#define EPOCHS 5
#define TRAIN_SHARE 0.9
#define NEW_TOKENS 40
#define SEED 42
#define WEIGHTS_PATH "weights.bin"

static const char USAGE[] =
    "usage:\n"
    "  llm bpe <corpus.txt> <merges.bin>            learn the tokenizer\n"
    "  llm tokenize <merges.bin> <text>             show the tokens of a text\n"
    "  llm train <corpus.txt> <merges.bin> [epochs] train and write " WEIGHTS_PATH "\n"
    "  llm eval <corpus.txt> <merges.bin>           untrained vs trained loss\n"
    "  llm run <merges.bin> <prompt> [new_tokens]   continue a text\n";

static void fail(const char *message, const char *detail) {
    fprintf(stderr, "error: %s %s\n", message, detail);
    exit(EXIT_FAILURE);
}

static unsigned char *read_file(const char *path, int *len) {
    FILE *f = fopen(path, "rb");
    if (!f) fail("cannot open", path);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    if (size < 0 || size > INT_MAX) fail("unsupported file size:", path);
    rewind(f);
    unsigned char *text = checked_calloc((size_t)size + 1, 1);
    if (fread(text, 1, size, f) != (size_t)size) fail("cannot read", path);
    fclose(f);
    *len = (int)size;
    return text;
}

static int parse_count(const char *text) {
    char *end;
    const long value = strtol(text, &end, 10);
    if (*end || value < 1 || value > 1000000) fail("not a valid count:", text);
    return (int)value;
}

static Tokenizer load_tokenizer(const char *path) {
    Tokenizer tok;
    if (!bpe_load(&tok, path)) fail("cannot load tokenizer from", path);
    return tok;
}

static GPTModel *create_model(const Tokenizer *tok, int batch) {
    rng_seed(SEED);
    return gpt_create((GPTConfig){
        .vocab_size = tok->vocab_size,
        .context_length = CONTEXT_LENGTH,
        .emb_dim = EMB_DIM,
        .n_heads = N_HEADS,
        .n_layers = N_LAYERS,
        .drop_rate = DROP_RATE,
    }, batch);
}

static int *encode_file(const Tokenizer *tok, const char *path, int *num_tokens) {
    int len;
    unsigned char *text = read_file(path, &len);
    int *tokens = bpe_encode(tok, text, len, num_tokens);
    free(text);
    return tokens;
}

static void command_bpe(const char *corpus_path, const char *merges_path) {
    int len;
    int num_tokens;
    unsigned char *text = read_file(corpus_path, &len);
    Tokenizer tok = bpe_train(text, len, VOCAB_SIZE);
    if (!bpe_save(&tok, merges_path)) fail("cannot write", merges_path);
    free(bpe_encode(&tok, text, len, &num_tokens));
    printf("%d merges, %d bytes -> %d tokens (%.2fx)\n", tok.num_merges, len,
           num_tokens, num_tokens ? (double)len / num_tokens : 0.0);
    bpe_free(&tok);
    free(text);
}

static void command_tokenize(const char *merges_path, const char *text) {
    Tokenizer tok = load_tokenizer(merges_path);
    int num_ids;
    int *ids = bpe_encode(&tok, (const unsigned char *)text, (int)strlen(text), &num_ids);
    printf("%d tokens:", num_ids);
    for (int i = 0; i < num_ids; i++) printf(" %d", ids[i]);
    printf("\n|");
    for (int i = 0; i < num_ids; i++) {
        fwrite(tok.pieces[ids[i]].bytes, 1, tok.pieces[ids[i]].len, stdout);
        printf("|");
    }
    printf("\n");
    free(ids);
    bpe_free(&tok);
}

static void command_train(const char *corpus_path, const char *merges_path, int epochs) {
    Tokenizer tok = load_tokenizer(merges_path);
    int num_tokens;
    int *tokens = encode_file(&tok, corpus_path, &num_tokens);
    const int num_train = (int)(num_tokens * TRAIN_SHARE);
    GPTModel *model = create_model(&tok, BATCH_SIZE);
    printf("%d parameters, %d training tokens, %d validation tokens\n",
           gpt_count_params(model), num_train, num_tokens - num_train);
    const int ok = train(model, tokens, num_train, tokens + num_train,
                         num_tokens - num_train, epochs, LEARNING_RATE, WEIGHTS_PATH);
    gpt_free(model);
    free(tokens);
    bpe_free(&tok);
    if (!ok) exit(EXIT_FAILURE);
}

static void command_eval(const char *corpus_path, const char *merges_path) {
    Tokenizer tok = load_tokenizer(merges_path);
    int num_tokens;
    int *tokens = encode_file(&tok, corpus_path, &num_tokens);
    const int num_train = (int)(num_tokens * TRAIN_SHARE);
    GPTModel *model = create_model(&tok, 1);
    const float random_loss = evaluate(model, tokens + num_train, num_tokens - num_train);
    if (!gpt_load(model, WEIGHTS_PATH)) fail("cannot load weights from", WEIGHTS_PATH);
    const float trained_loss = evaluate(model, tokens + num_train, num_tokens - num_train);
    printf("guessing at random   %.4f  (perplexity %d)\n",
           logf((float)tok.vocab_size), tok.vocab_size);
    printf("untrained weights    %.4f  (perplexity %.1f)\n", random_loss, expf(random_loss));
    printf("trained weights      %.4f  (perplexity %.1f)\n", trained_loss, expf(trained_loss));
    gpt_free(model);
    free(tokens);
    bpe_free(&tok);
}

static void command_run(const char *merges_path, const char *prompt, int new_tokens) {
    Tokenizer tok = load_tokenizer(merges_path);
    int num_ids;
    int *ids = bpe_encode(&tok, (const unsigned char *)prompt, (int)strlen(prompt), &num_ids);
    if (num_ids == 0) fail("the prompt is empty", "");
    ids = realloc(ids, (size_t)(num_ids + new_tokens) * sizeof(int));
    if (!ids) fail("out of memory", "");

    GPTModel *model = create_model(&tok, 1);
    FILE *weights = fopen(WEIGHTS_PATH, "rb");
    if (!weights) {
        fprintf(stderr, "[no %s found, using random init]\n", WEIGHTS_PATH);
    } else {
        fclose(weights);
        if (!gpt_load(model, WEIGHTS_PATH)) fail("weights do not fit the model:", WEIGHTS_PATH);
    }
    num_ids = gpt_generate(model, ids, num_ids, new_tokens);

    int len;
    unsigned char *text = bpe_decode(&tok, ids, num_ids, &len);
    fwrite(text, 1, len, stdout);
    printf("\n");
    free(text);
    free(ids);
    gpt_free(model);
    bpe_free(&tok);
}

int main(int argc, char **argv) {
    const char *command = argc > 1 ? argv[1] : "";
    if (!strcmp(command, "bpe") && argc == 4) {
        command_bpe(argv[2], argv[3]);
    } else if (!strcmp(command, "tokenize") && argc == 4) {
        command_tokenize(argv[2], argv[3]);
    } else if (!strcmp(command, "train") && (argc == 4 || argc == 5)) {
        command_train(argv[2], argv[3], argc == 5 ? parse_count(argv[4]) : EPOCHS);
    } else if (!strcmp(command, "eval") && argc == 4) {
        command_eval(argv[2], argv[3]);
    } else if (!strcmp(command, "run") && (argc == 4 || argc == 5)) {
        command_run(argv[2], argv[3], argc == 5 ? parse_count(argv[4]) : NEW_TOKENS);
    } else {
        fputs(USAGE, stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
