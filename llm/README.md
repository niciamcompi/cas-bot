# LLM from Scratch

A small GPT in pure C11: no libraries, no autograd, no GPU. It follows the
architecture described in Bernardo Olisan's article
[Building an LLM From Scratch](https://blog.bernardoolisan.com/posts/building-an-llm-from-scratch-in-c).
The code is a separate implementation and independent of the CAS-Bot.

## Quick start

Requires a C compiler, `make` and `curl` (Linux, macOS or WSL).

```
make            # build ./llm
make test       # run the tests
make train      # download the corpus, learn the tokenizer, train the model
./llm run merges.bin "First Citizen:"
```

| Command | Purpose |
|---|---|
| `./llm bpe <corpus> <merges.bin>` | Learn the BPE tokenizer |
| `./llm tokenize <merges.bin> <text>` | Show the tokens of a text |
| `./llm train <corpus> <merges.bin> [epochs]` | Train and write `weights.bin` |
| `./llm eval <corpus> <merges.bin>` | Compare untrained and trained loss |
| `./llm run <merges.bin> <prompt> [new_tokens]` | Continue a text |

Corpus, tokenizer and weights are generated files and not under version control.

## Architecture

| | |
|---|---|
| Vocabulary | 2,048 (256 bytes + 1,792 merges) |
| Context length | 64 tokens |
| Embedding dimension | 128 |
| Transformer blocks | 4, pre-norm with shortcuts |
| Attention heads | 8 with 16 dimensions each, causal mask |
| Feed-forward network | 128 -> 512 -> GELU -> 128 |
| Parameters | 1,258,240 |

As in the article, there is no output projection after the attention heads and
dropout is implemented but switched off.

| File | Content |
|---|---|
| `src/tensor.c` | Tensors, random numbers, matrix multiplication |
| `src/bpe.c` | Byte pair encoding |
| `src/layers.c` | Forward and backward pass of each layer |
| `src/model.c` | Transformer blocks, GPT model, loss, text generation |
| `src/train.c` | AdamW, learning rate schedule, training loop |
| `src/main.c` | Hyperparameters and command line |

## Differences from the article

- The article leaves out training. Backpropagation, AdamW, gradient clipping and
  the learning rate schedule were added here and are checked against numerical
  gradients in `tests/test_llm.c`.
- The data loader shuffles window positions instead of copying all windows into
  memory, which the article names as the better solution.
- The last 10% of the corpus are held out. `weights.bin` holds the epoch with the
  lowest validation loss.

## Results

Default settings (batch size 2, learning rate 1e-3, 8 epochs), about 20 minutes on
one core of a 2.3 GHz Xeon. The loss is measured on the held-out text.

| | Loss | Perplexity |
|---|---|---|
| Guessing at random, ln(2048) | 7.62 | 2,048 |
| Untrained weights | 7.63 | 2,066 |
| Trained weights | 4.88 | 132 |

The article reports 3.95, but for a batch of its training text, so the numbers are not
comparable. The training loss of the last epoch here is 4.21.

More epochs still help a little: a run planned for 14 epochs was at 4.76 after 12.

```
$ ./llm run merges.bin "ROMEO:" 40
ROMEO: and the kingdom, I dream not.
But if not, my lord, that is not the kingdom unge
That is not the kingdom unclectory
```

The model picks up spelling, line structure and speaker names, but no meaning.
Decoding is greedy, so the same prompt always gives the same text and phrases repeat.
