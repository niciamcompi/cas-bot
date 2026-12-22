#ifndef TRAIN_H
#define TRAIN_H

#include "model.h"

// Mean loss over all non-overlapping windows of the token stream
float evaluate(GPTModel *model, const int *tokens, int num_tokens);
// One forward pass, backward pass and gradient computation, returns the loss
float compute_gradients(GPTModel *model, const int *inputs, const int *targets,
                        int batch, int seq_len);
// Saves the weights with the lowest validation loss, returns 0 on failure
int train(GPTModel *model, const int *train_tokens, int num_train,
          const int *val_tokens, int num_val, int epochs, float learning_rate,
          const char *weights_path);

#endif
