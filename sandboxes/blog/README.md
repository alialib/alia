# Blog demos

Each directory here with a `main.cpp` is the demo program for a post on the
Alia blog. It builds as `alia_blog_<directory>` (with dashes turned into
underscores), so adding a directory is all it takes to add a target. The
program is built from all the C and C++ files in its directory, so a demo can
show a component written against the C ABI next to its C++ version (as
`hello-world/counter.c` does).

`entries.hpp` lets one program hold several components that a post embeds
separately. An entry can also show its substrate below it, live
(`substrate_view.hpp`), which needs a development build (see
`scripts/build-emscripten.bat`). Regions of the source marked with
`/// [<name>]` comments can be pulled into a post's code blocks.

On the web, the page names the entry to run. A native build takes the entry's
name as its first command-line argument (e.g.,
`alia_blog_substrate_test keyed-substrate`), and without one, it runs the
first entry. A name that the program doesn't have shows a page that lists the
entries that it does have.

`substrate-test` isn't a post's demo. It's a test bed for the substrate view,
with blocks nested inside each other and keyed blocks (in a list, a list in a
conditional block and two lists that share a key table), and it isn't meant
to be published.

Published demos are frozen in the blog, along with their source, so a
directory here can be deleted (or reused) once its post is published. See
`WRITING.md` in the blog's repository for how to publish one.
