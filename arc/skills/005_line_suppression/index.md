# Line-local suppression

`zverify(suppress: x, y)` disables the given checks at findings on the same
physical line as the comment. The rule works before or after the finding and
leaves the surrounding `push`, `pop`, `disable`, and `enable` state intact.
The [directive reference](../000_new_environment/plan.md#intentional-code-and-lint-suppressions)
shows the syntax for C++ and Markdown.

All 43 verifier tests passed. They cover trailing and leading comments,
multiple check IDs, unknown IDs, nested state, CRLF input, and inline
Markdown comments. A Zu scan covered 138 files and reproduced the 60 findings
that remained after the result enum became unnamed.
