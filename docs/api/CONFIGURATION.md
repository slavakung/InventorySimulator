# Configuration API

`Config::FromYamlFile` implements a stable YAML subset suitable for v1 examples and deployment scripts. Supported constructs are nested mappings through spaces, scalar strings/numbers/booleans, comments, and inline lists.

Unsupported YAML features such as anchors, multiline blocks, tags, and arbitrary sequences are rejected or should be handled by a future external parser adapter.
