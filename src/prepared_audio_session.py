"""Bounded, process-local memoization for byte-exact audio-encoder inputs."""

from collections import OrderedDict

MAX_PAIRS = 4
MAX_GUIDE_BYTES = 9 * 1024 * 1024
MAX_MEMO_BYTES = 16 * 1024 * 1024


def write_guides(pairs, encode, *, max_memo_bytes=MAX_MEMO_BYTES, written=None):
    """Use one live encoder; only freshly generated immutable bytes enter the memo."""
    pairs = tuple(pairs)
    if not 1 <= len(pairs) <= MAX_PAIRS:
        raise ValueError(f"Expected 1 to {MAX_PAIRS} audio guide pairs")
    inputs = {source.resolve() for source, _ in pairs}
    targets = [target.resolve() for _, target in pairs]
    if len(set(targets)) != len(targets) or inputs.intersection(targets):
        raise ValueError("Guide destinations must be distinct and cannot replace inputs")
    for _, target in pairs:
        if target.exists() or target.is_symlink():
            raise FileExistsError(target)

    memo = OrderedDict()
    size = 0
    for source, target in pairs:
        with source.open("rb") as stream:
            wav = stream.read(MAX_GUIDE_BYTES + 1)
        if len(wav) > MAX_GUIDE_BYTES:
            raise ValueError("Prepared guide is larger than 9 MiB")
        hit = wav in memo
        if hit:
            latent = memo[wav]
            memo.move_to_end(wav)
        else:
            latent = encode(wav)
            weight = len(wav) + len(latent)
            if weight <= max_memo_bytes:
                while size + weight > max_memo_bytes:
                    old_wav, old_latent = memo.popitem(last=False)
                    size -= len(old_wav) + len(old_latent)
                memo[wav] = latent
                size += weight
        with target.open("xb") as stream:
            stream.write(latent)
        if written is not None:
            written(wav, latent)
        yield hit
