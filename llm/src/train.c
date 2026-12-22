#include "train.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BETA1 0.9f
#define BETA2 0.999f
#define ADAM_EPS 1e-8f
#define WEIGHT_DECAY 0.1f
#define MAX_GRAD_NORM 1.0f
#define WARMUP_STEPS 200
#define MIN_LR_FACTOR 0.05f
#define LOG_EVERY 500
#define HALF_CIRCLE 3.14159265f

typedef struct {
    float **m;
    float **v;
    int step;
} AdamW;

static AdamW adamw_create(const GPTModel *model) {
    AdamW opt = {
        .m = checked_calloc(model->num_params, sizeof(float *)),
        .v = checked_calloc(model->num_params, sizeof(float *)),
    };
    for (int i = 0; i < model->num_params; i++) {
        opt.m[i] = checked_calloc(model->params[i]->size, sizeof(float));
        opt.v[i] = checked_calloc(model->params[i]->size, sizeof(float));
    }
    return opt;
}

static void adamw_free(AdamW *opt, int num_params) {
    for (int i = 0; i < num_params; i++) {
        free(opt->m[i]);
        free(opt->v[i]);
    }
    free(opt->m);
    free(opt->v);
}

// Factor that shrinks the gradient if its overall norm is too large
static float clip_factor(const GPTModel *model) {
    double sum = 0.0;
    for (int i = 0; i < model->num_params; i++) {
        const Tensor *p = model->params[i];
        for (int d = 0; d < p->size; d++) sum += (double)p->grad[d] * p->grad[d];
    }
    const float norm = (float)sqrt(sum);
    return norm > MAX_GRAD_NORM ? MAX_GRAD_NORM / norm : 1.0f;
}

static void adamw_step(AdamW *opt, GPTModel *model, float lr) {
    const float clip = clip_factor(model);
    opt->step++;
    const float correction1 = 1.0f - powf(BETA1, (float)opt->step);
    const float correction2 = 1.0f - powf(BETA2, (float)opt->step);
    for (int i = 0; i < model->num_params; i++) {
        Tensor *p = model->params[i];
        float *restrict data = p->data;
        const float *restrict grad = p->grad;
        float *restrict m = opt->m[i];
        float *restrict v = opt->v[i];
        // Biases and norms are not decayed
        const float decay = p->ndim > 1 ? 1.0f - lr * WEIGHT_DECAY : 1.0f;
        for (int d = 0; d < p->size; d++) {
            const float g = clip * grad[d];
            m[d] = BETA1 * m[d] + (1.0f - BETA1) * g;
            v[d] = BETA2 * v[d] + (1.0f - BETA2) * g * g;
            data[d] = decay * data[d]
                    - lr * (m[d] / correction1) / (sqrtf(v[d] / correction2) + ADAM_EPS);
        }
    }
}

// Linear warmup followed by a cosine decay
static float scheduled_lr(float base, int step, int total_steps) {
    if (step < WARMUP_STEPS) return base * (step + 1) / WARMUP_STEPS;
    const float progress = (float)(step - WARMUP_STEPS) / (total_steps - WARMUP_STEPS);
    const float cosine = 0.5f * (1.0f + cosf(HALF_CIRCLE * progress));
    return base * (MIN_LR_FACTOR + (1.0f - MIN_LR_FACTOR) * cosine);
}

// Targets are the inputs shifted by one token
static void load_batch(const int *tokens, const int *starts, int batch, int context,
                       int *inputs, int *targets) {
    for (int b = 0; b < batch; b++) {
        memcpy(inputs + b * context, tokens + starts[b], context * sizeof(int));
        memcpy(targets + b * context, tokens + starts[b] + 1, context * sizeof(int));
    }
}

// Fisher-Yates on the window starts, the tokens themselves never move
static void shuffle(int *values, int count) {
    for (int i = count - 1; i > 0; i--) {
        const int j = (int)(rng_next() % (uint32_t)(i + 1));
        const int tmp = values[i];
        values[i] = values[j];
        values[j] = tmp;
    }
}

static int count_windows(int num_tokens, int context) {
    return num_tokens > context ? (num_tokens - 1) / context : 0;
}

float evaluate(GPTModel *model, const int *tokens, int num_tokens) {
    const int context = model->cfg.context_length;
    const int windows = count_windows(num_tokens, context);
    double total = 0.0;
    for (int w = 0; w < windows; w++) {
        gpt_forward(model, tokens + w * context, 1, context, 0);
        total += gpt_loss(model, tokens + w * context + 1, context, 0);
    }
    return windows ? (float)(total / windows) : NAN;
}

float compute_gradients(GPTModel *model, const int *inputs, const int *targets,
                        int batch, int seq_len) {
    gpt_zero_grad(model);
    gpt_forward(model, inputs, batch, seq_len, 1);
    const float loss = gpt_loss(model, targets, batch * seq_len, 1);
    gpt_backward(model, inputs, batch, seq_len);
    return loss;
}

int train(GPTModel *model, const int *train_tokens, int num_train,
          const int *val_tokens, int num_val, int epochs, float learning_rate,
          const char *weights_path) {
    const int context = model->cfg.context_length;
    const int batch = model->max_batch;
    // One window is given up, so that a random offset fits in every epoch
    const int windows = count_windows(num_train, context) - 1;
    const int steps_per_epoch = windows / batch;
    if (steps_per_epoch < 1 || count_windows(num_val, context) < 1) {
        fprintf(stderr, "error: corpus too small for this context length\n");
        return 0;
    }
    int *starts = checked_calloc(windows, sizeof(int));
    int *inputs = checked_calloc((size_t)batch * context, sizeof(int));
    int *targets = checked_calloc((size_t)batch * context, sizeof(int));
    AdamW opt = adamw_create(model);
    float best_val = INFINITY;
    int ok = 1;
    const clock_t start_time = clock();

    for (int epoch = 0; ok && epoch < epochs; epoch++) {
        // A new offset shifts the window borders each epoch
        const int offset = (int)(rng_next() % (uint32_t)context);
        for (int w = 0; w < windows; w++) starts[w] = offset + w * context;
        shuffle(starts, windows);
        double epoch_loss = 0.0;
        for (int s = 0; s < steps_per_epoch; s++) {
            load_batch(train_tokens, starts + s * batch, batch, context, inputs, targets);
            const float loss = compute_gradients(model, inputs, targets, batch, context);
            adamw_step(&opt, model,
                       scheduled_lr(learning_rate, opt.step, epochs * steps_per_epoch));
            epoch_loss += loss;
            if (opt.step % LOG_EVERY == 0) {
                printf("  step %6d  loss %.4f\n", opt.step, epoch_loss / (s + 1));
                fflush(stdout);
            }
        }
        const float val_loss = evaluate(model, val_tokens, num_val);
        const int improved = val_loss < best_val;
        printf("epoch %d/%d  train %.4f  val %.4f  perplexity %.1f  %.0f s%s\n",
               epoch + 1, epochs, epoch_loss / steps_per_epoch, val_loss, expf(val_loss),
               (double)(clock() - start_time) / CLOCKS_PER_SEC, improved ? "  [saved]" : "");
        fflush(stdout);
        if (improved) {
            best_val = val_loss;
            ok = gpt_save(model, weights_path);
            if (!ok) fprintf(stderr, "error: cannot write %s\n", weights_path);
        }
    }
    if (ok && isinf(best_val)) {
        fprintf(stderr, "error: training diverged, no weights saved\n");
        ok = 0;
    }
    adamw_free(&opt, model->num_params);
    free(starts);
    free(inputs);
    free(targets);
    return ok;
}
