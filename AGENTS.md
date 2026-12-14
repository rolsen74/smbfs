# Working in this repository

This repository continues Olaf Barthel's SMBFS network filesystem for
AmigaOS. It supports SMB1/CIFS and SMB2. Use the original `source_code/` tree at commit `fba8b8b` as
the reference for original behavior. Keep the Shell and Workbench entry
points, AmigaDOS packet handling, mount lifecycle, and file operations
compatible when changing the build or refactoring the source.

The current build targets PowerPC AmigaOS 4 with newlib and an AmiTCP
V3-compatible socket interface. Keep SDK calls in the modules that own
the corresponding Amiga libraries, interfaces, and devices.

## File layout

EGM artifact directory: docs/

- Keep the SMB1 backend, its transport, and its wire-format headers in
  `src/smb1/`. The shared backend interface is `src/smb_abstraction.h`.
  Keep its server and file handles opaque to the AmigaDOS handler.
- Keep the AmigaDOS handler and file vectors in `src/main.c` and
  `src/filesystem_vectors.c`. Both packet and vector entry points use
  the shared handler and backend interface.
- Keep the libsmb2 adapter in `src/smb2/` and backend dispatch in
  `src/smb_backend.c`. The AmigaOS 4 libsmb2 sources are bundled in
  `src/smb2/libsmb2/`. Preserve their upstream notices and put build
  outputs under `obj/`.
- Compiled executables go in `bin/`. Objects and dependencies go in
  `obj/`. The user manual and release history are in `documentation/`.
- Use the byte-order helpers in `src/smb1/` for wire fields.
  Check packet bounds, integer conversions, and ownership at the protocol
  and AmigaDOS boundaries.

## Licensing

Distribute the combined SMBFS program under GPL version 2 as provided in
`LICENSE`. The original Sharity-Light distribution specifies version 2.
Preserve inherited copyright, attribution, and license notices, including
the terms on separately licensed files. Keep GPL-2.0-or-later notices on
files that grant that choice. Use GPL-2.0-or-later for new port contributions.

## C style

Match the surrounding style in imported files. Use the following header for new port-authored C sources and headers. Use the same text in `#` comments for new Python files, after any shebang or encoding declaration.

```c

/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

```

For new port-authored C files, follow these conventions.

- Use `// --` section markers around functions.
- Put a function's return type, including `static` or section qualifiers, on its own line. Put the function name and parameter list on the next line.
- Use tabs for indentation. Put each opening and closing brace on its own line, with the opening brace at the same indentation as its `if`, `while`, `switch`, `case`, or other control statement. Follow local alignment.
- For a null or false check, prefer `if ( ! xx )` over `if ( xx == NULL )`. Put parentheses around each part of a compound `if` or `while` condition, as in `if ( ( xx ) && ( yy ) )` or `while( ( xx ) && ( yy ) || ( zz ) )`.
- Leave one blank line before an `if` when it follows another statement, including an assignment. An `if` at the start of a block can follow the opening brace directly. Leave one blank line after the completed `if` block before the next statement. Keep an attached `else` or `else if` directly after its `if` block. Also separate successive `while` blocks and other completed control-flow blocks from the next logical step.
- Put a blank line before and after every statement that calls a function when it is next to another statement, including a call assigned to a variable or used in an `if` condition. No blank line is needed immediately inside an opening or closing brace. Keep consecutive assignments without calls together.
- Write value returns with an outer pair of parentheses and spaces: `return ( TRUE );`, `return ( value );`, or `return ( GetValue() );`. Keep plain `return;` in `void` functions.
- Leave one blank line before a `return` when it follows another statement or a completed block. A `return` that is the first statement inside `{` does not need a blank line.
- Declare one variable per line.
- At the start of each function or block, declare local `struct` and `enum` variables first, including pointers to those types. Leave one blank line before the remaining declarations.
- Declare locals without initializers. After all declarations, leave one blank line before assigning initial values. Leave one more blank line between those assignments and the rest of the code. Skip groups that have no entries.
- Use the fixed-width types in `src/smbfs_types.h` for SMBFS-owned values, buffers, and function declarations. Use `PTR` and `CONST_PTR` for untyped storage and `STR` and `CONST_STR` for text. Use Amiga SDK types where DOS, Exec, and socket APIs require them. Keep standard types such as `size_t`, `time_t`, and `off_t` where their semantics apply.
- Keep comments short and explain format constraints, ownership, or unusual control flow.

```c
if ( ! xx )
{
	return ( FALSE );
}

if ( ( xx ) && ( yy ) )
{
	DoSomething();
}

while( ( xx ) && ( yy ) || ( zz ) )
{
	DoMore();
}
```

## Build and verification

Run GNU Make from the repository root with the `ppc-amigaos-gcc`
toolchain and AmigaOS 4 SDK. The build uses newlib and the SDK's BSD
socket headers.

```sh
make
make -f makefile_archive
lha t smbfs.lha
```

The executable is `bin/smbfs`. The archive contains the `smbfs` drawer
with the executable, manual, release history, and LICENSE.

Report build and runtime checks separately. When an AmigaOS 4 target and
an SMBv1 server are available, verify the mount, directory access, and
unmount behavior after changes to the corresponding code.
