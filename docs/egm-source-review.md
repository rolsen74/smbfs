# SMBFS source review

Three independent EGM reviewers covered all files under `src/`, including the DOS handler and file vectors, SMB transport and request handlers, support code, generated code pages and their generators, headers, and legacy m68k assembly. The review applied EGM's independent review method to the working source tree. The PowerPC build covers the active AmigaOS 4 sources.

## Changes

- Corrected pooled allocation sizing and initialization, cleaned up incomplete opens and mount parsing, and arranged for a successful shutdown packet to complete after DOS node removal.
- Checked session frames, SMB packet lengths, TRANS2 fragments, negotiation responses, and variable-length directory entries before accessing their contents. Handled short sends and validated file data boundaries and reported transfer sizes. Accepted both commands used in raw-write completion replies so Samba transfers remain compatible.
- Corrected directory cache ownership and resume positions, retained confirmed partial I/O, and handled offsets and disk capacity without silently dropping high bits.
- Validated SMB URL escaping and authority boundaries, corrected multiword arithmetic and unsigned MD4 byte assembly, preserved exact-node removal in the splay tree, and fixed the ExAll example's success status.

## Verification

- PowerPC AmigaOS 4 release, debug with SMB dumps, dump-only, and ExAll builds passed with `-Wall -Wextra -Werror`. GCC's analyzer passed for the C sources built with the AmigaOS toolchain. The host code-page generators and their generated C compiled with warnings treated as errors.
- `lha t smbfs.lha` passed. The executable extracted from the archive matched `bin/smbfs` byte for byte.
- The AmigaOS 4.1 guest mounted a Samba SMB1 share using an SMB URL. DOS file vectors, 64-bit seek and record locking, flush, directory listing and ExAll, and volume information passed. Two directory enumerations alternated successfully with one cache table. With scatter/gather enabled, both the upload and the server-side copy of a 150,000-byte fixture matched the original. Samba reported clean disconnect after `Break`.
- Host checks compared 10,004 multiword multiplication and division cases with arbitrary-precision arithmetic.

## Remaining coverage

The legacy m68k assembly received static review. Older dialects, authenticated sessions, concurrent shutdown, and individual command-specific diagnostic decoders have limited runtime coverage. Cache-table resizing can leave previous server search handles open until the SMB session closes.
