'''Validate and replay the pinned offlineasm table without inventing entries.'''
import re
HEADER_MAGIC = (776207718, 1132052410)
ENTRY_MAGIC = (1549236935, 267773781)


def replay_table(header):
    '''Keep compiler expressions and configuration ID in their original order.

    The caller still has to evaluate the expressions with the target compiler.
    Never add a dummy payload: offlineasm counts every entry marker, including
    the last one, and consumes exactly one value following each marker.
    '''
    anchor = 'offsetExtractorTable[] = {'
    if header.count(anchor) != 1:
        raise ValueError('expected exactly one offlineasm offset table')
    body = header.split(anchor, 1)[1].split('};', 1)[0]
    tokens, depth, start = [], 0, 0
    for i, ch in enumerate(body):
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
            if depth < 0:
                raise ValueError('unbalanced offlineasm expression')
        elif ch == ',' and not depth:
            tokens.append(body[start:i].strip())
            start = i + 1
    if depth:
        raise ValueError('unbalanced offlineasm expression')
    if body[start:].strip():
        tokens.append(body[start:].strip())

    def integer(token):
        match = re.fullmatch(r'(?:unsigned\((\d+)\)|(\d+))', token)
        if not match:
            raise ValueError(f'expected integer framing token, got {token!r}')
        return int(match[1] or match[2])

    if len(tokens) < 8 or (len(tokens) - 5) % 3:
        raise ValueError('incomplete offlineasm offset table')
    if tuple(map(integer, tokens[:4])) != HEADER_MAGIC + ENTRY_MAGIC:
        raise ValueError('unrecognized offlineasm table framing')
    config = integer(tokens[4])
    payloads = []
    for i in range(5, len(tokens), 3):
        if tuple(map(integer, tokens[i:i + 2])) != ENTRY_MAGIC:
            raise ValueError('unrecognized offlineasm entry framing')
        if not tokens[i + 2]:
            raise ValueError('missing offlineasm payload')
        payloads.append(tokens[i + 2])
    lines = [*(f'{n},' for n in HEADER_MAGIC + ENTRY_MAGIC), f'{config},']
    for payload in payloads:
        lines.extend([*(f'{n},' for n in ENTRY_MAGIC), f'{payload},'])
    return '\n'.join(lines) + '\n', config, len(payloads)
