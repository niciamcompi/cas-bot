#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/bpe.h"
#include "../src/model.h"
#include "../src/train.h"

static int failures = 0;

static void check(int condition, const char *name) {
    printf("%s  %s\n", condition ? "ok  " : "FAIL", name);
    failures += !condition;
}

static Tokenizer train_on(const char *text, int vocab_size) {
    return bpe_train((const unsigned char *)text, (int)strlen(text), vocab_size);
}

static int piece_is(const Tokenizer *tok, int id, const char *expected) {
    return id < tok->vocab_size && tok->pieces[id].len == (int)strlen(expected)
        && !memcmp(tok->pieces[id].bytes, expected, strlen(expected));
}

static void test_bpe(void) {
    Tokenizer tok = train_on("banana bandana", 300);
    check(tok.num_merges == 3 && piece_is(&tok, 256, "an") && piece_is(&tok, 257, "ban")
          && piece_is(&tok, 258, "ana"), "bpe learns an, ban, ana from 'banana bandana'");

    int num_ids;
    int *ids = bpe_encode(&tok, (const unsigned char *)"banana bandana", 14, &num_ids);
    check(num_ids == 6, "bpe compresses 14 letters to 6 tokens");
    free(ids);

    const unsigned char raw[] = {0, 'b', 'a', 'n', 0, 0xC3, 0xA4, 0xFF, 'a', 'n'};
    int len;
    ids = bpe_encode(&tok, raw, sizeof(raw), &num_ids);
    unsigned char *decoded = bpe_decode(&tok, ids, num_ids, &len);
    check(len == (int)sizeof(raw) && !memcmp(raw, decoded, sizeof(raw)),
          "bpe round trip is exact for arbitrary bytes");
    free(decoded);
    free(ids);

    Tokenizer loaded;
    const char *path = "build/test_merges.bin";
    check(bpe_save(&tok, path) && bpe_load(&loaded, path)
          && loaded.num_merges == tok.num_merges && piece_is(&loaded, 257, "ban"),
          "bpe survives saving and loading");
    bpe_free(&loaded);
    bpe_free(&tok);

    tok = train_on("aaabdaaabac", 258);
    check(piece_is(&tok, 256, "aa") && piece_is(&tok, 257, "aaa"),
          "bpe learns aa, aaa from 'aaabdaaabac'");
    bpe_free(&tok);
}

static void test_softmax(void) {
    float x[] = {1000.0f, 1000.0f, -INFINITY};
    softmax(x, 3);
    check(fabsf(x[0] - 0.5f) < 1e-6f && fabsf(x[1] - 0.5f) < 1e-6f && x[2] == 0.0f,
          "softmax handles large scores and the mask");
}

static void test_full_size_model(void) {
    rng_seed(1);
    GPTModel *model = gpt_create((GPTConfig){2048, 64, 128, 8, 4, 0.0f}, 1);
    check(gpt_count_params(model) == 1258240, "model has 1,258,240 parameters");

    int ids[65];
    for (int i = 0; i < 65; i++) ids[i] = (int)(rng_next() % 2048);
    gpt_forward(model, ids, 1, 64, 0);
    const float loss = gpt_loss(model, ids + 1, 64, 0);
    check(fabsf(loss - logf(2048.0f)) < 0.05f, "untrained loss is about ln(2048)");
    gpt_free(model);
}

static void test_causality(void) {
    rng_seed(2);
    GPTModel *model = gpt_create((GPTConfig){20, 8, 16, 4, 2, 0.0f}, 1);
    int ids[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    float before[8 * 20];
    gpt_forward(model, ids, 1, 8, 0);
    memcpy(before, model->logits.data, sizeof(before));
    ids[5] = 15;
    gpt_forward(model, ids, 1, 8, 0);
    check(!memcmp(before, model->logits.data, 5 * 20 * sizeof(float)),
          "a changed token leaves earlier positions untouched");
    check(memcmp(before + 5 * 20, model->logits.data + 5 * 20, 20 * sizeof(float))
          && memcmp(before + 7 * 20, model->logits.data + 7 * 20, 20 * sizeof(float)),
          "a changed token affects itself and later positions");
    gpt_free(model);
}

static float seeded_loss(GPTModel *model, const int *inputs, const int *targets,
                         int batch, int seq_len) {
    rng_seed(7);
    gpt_forward(model, inputs, batch, seq_len, 1);
    return gpt_loss(model, targets, batch * seq_len, 0);
}

// Compares every parameter tensor with a central difference along a random
// direction that is mixed with the gradient itself
static void test_gradients(float drop_rate, const char *name) {
    enum { BATCH = 2, SEQ = 5 };
    const float eps = 1e-2f;
    rng_seed(3);
    // One position less than the context length, to cover partly filled buffers
    GPTModel *model = gpt_create((GPTConfig){11, SEQ + 1, 12, 3, 2, drop_rate}, BATCH);
    // Larger weights than at the start of training, to leave the linear regime
    for (int i = 0; i < model->num_params; i++) {
        Tensor *p = model->params[i];
        for (int d = 0; d < p->size; d++) p->data[d] += 0.6f * (rng_uniform() - 0.5f);
    }
    int inputs[BATCH * SEQ];
    int targets[BATCH * SEQ];
    for (int i = 0; i < BATCH * SEQ; i++) {
        inputs[i] = (int)(rng_next() % 11);
        targets[i] = (int)(rng_next() % 11);
    }
    rng_seed(7);
    compute_gradients(model, inputs, targets, BATCH, SEQ);

    float worst = 0.0f;
    for (int i = 0; i < model->num_params; i++) {
        Tensor *p = model->params[i];
        float *original = checked_calloc(p->size, sizeof(float));
        float *direction = checked_calloc(p->size, sizeof(float));
        memcpy(original, p->data, p->size * sizeof(float));
        double grad_norm = 0.0;
        for (int d = 0; d < p->size; d++) grad_norm += (double)p->grad[d] * p->grad[d];
        grad_norm = sqrt(grad_norm);
        for (int trial = 0; trial < 5; trial++) {
            double expected = 0.0;
            for (int d = 0; d < p->size; d++) {
                direction[d] = (float)(p->grad[d] / grad_norm)
                             + 2.0f * (rng_uniform() - 0.5f) / sqrtf((float)p->size);
                expected += (double)direction[d] * p->grad[d];
            }
            for (int d = 0; d < p->size; d++) p->data[d] = original[d] + eps * direction[d];
            const float up = seeded_loss(model, inputs, targets, BATCH, SEQ);
            for (int d = 0; d < p->size; d++) p->data[d] = original[d] - eps * direction[d];
            const float down = seeded_loss(model, inputs, targets, BATCH, SEQ);
            memcpy(p->data, original, p->size * sizeof(float));
            rng_seed((uint32_t)(100 * i + trial + 1));
            const double measured = (up - down) / (2.0 * eps);
            worst = fmaxf(worst, (float)(fabs(measured - expected) / grad_norm));
        }
        free(original);
        free(direction);
    }
    printf("      worst relative gradient error: %.5f\n", worst);
    check(worst < 0.01f, name);
    gpt_free(model);
}

static void test_training_and_weights(void) {
    enum { LEN = 400 };
    const char *path = "build/test_weights.bin";
    const GPTConfig cfg = {10, 8, 16, 2, 2, 0.0f};
    int tokens[LEN];
    for (int i = 0; i < LEN; i++) tokens[i] = i % 10;
    rng_seed(4);
    GPTModel *model = gpt_create(cfg, 2);
    check(train(model, tokens, 300, tokens + 300, 100, 30, 5e-3f, path)
          && evaluate(model, tokens + 300, 100) < 0.1f, "training learns to count");
    GPTModel *restored = gpt_create(cfg, 1);
    int ids[13] = {3};
    check(gpt_load(restored, path) && gpt_generate(restored, ids, 1, 12) == 13
          && !memcmp(ids, tokens + 3, sizeof(ids)),
          "restored weights continue the sequence beyond the context length");
    GPTModel *other = gpt_create((GPTConfig){12, 8, 16, 2, 2, 0.0f}, 1);
    check(!gpt_load(other, path), "weights of another architecture are rejected");
    gpt_free(other);
    gpt_free(restored);
    gpt_free(model);
}

int main(void) {
    test_bpe();
    test_softmax();
    test_full_size_model();
    test_causality();
    test_gradients(0.0f, "backpropagation matches numerical gradients");
    test_gradients(0.2f, "backpropagation matches numerical gradients with dropout");
    test_training_and_weights();
    printf("%d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
