---
date: 2026-12-11
title: The cross-entropy from scores
files:
  - include/spatium/algebra/models/softmax.hpp
  - tests/test_softmax.cpp
---
`statistics/information.hpp` measures distributions given as probabilities; a model gives scores, and taking the probabilities first loses what the scores say where a chance is tiny and overflows past a score of about 709. `algebra/models/softmax.hpp` now has the two forms that work on the scores with the largest taken out: `log_sum_exp`, log sum exp(s_i) as its top and the log of a total whose every term is at most 1, over any range and walked twice, so scores computed on the fly need no buffer; and `cross_entropy_of_scores`, -log p_y = log_sum_exp(s) - s_y with its gradient at the scores, p - e_y, computed in the scalar of the gradient (a float score read as a double). `LinearSoftmax`'s own normaliser was a copy of the first and now calls it, its numbers unchanged. They live beside the softmax model rather than in `statistics/`, which includes `algebra/`. Held: against `statistics::cross_entropy` of the target and softmax(s) to 1e-13, each score's derivative against `Dual` to 1e-14, float scores giving what the scores widened first give, and scores near 1000 giving what they give less 1000, where the probabilities taken first are 0/0. A downstream trainer's loss over rows and groups of float logits, moved onto it, is the same to the bit on 400 random batches, the loss and every entry of the gradient.
