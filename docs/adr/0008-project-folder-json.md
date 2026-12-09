# A project is a folder with a JSON document, state files and copied media

A Project is a folder. Its document is JSON with stable key order, one note or automation point per line, and a schema version with forward migrations, so it can be read, diffed and kept in version control. YAML was rejected as harder to parse safely, TOML for handling deep nesting badly, a custom format for needing its own parser.

Plugin state is binary, so each plugin's state is a separate file under `state/`, referenced by id, rather than encoded inline where it would spoil diffs. Imported media is copied into the folder by default, without duplicates; a setting allows referencing files in place. Autosave is crash-safe.
