"""Break down navigation, divider rendering and screenshot scheduling."""

NAVIGATION = ('navArm', 'navFire', 'navBegin', 'navCurrent', 'navBlit', 'navRead', 'navReadDone',
              'navReady', 'navPublish', 'navPublished')
REQUEST = ('navArm', 'navFire', 'navReady', 'navPublish', 'navPublished')
STAGES = ('schedule', 'timer', 'validate', 'activate', 'allocate', 'blit', 'readback', 'cleanup',
          'queue', 'publish', 'waitPaint', 'paint')


def span(points, labels):
    if len(points) != len(labels) + 1 or points != sorted(points):
        raise ValueError('inconsistent interaction markers')
    return {key: b - a for key, a, b in zip(labels, points, points[1:])}


def save_schedule(events, saving):
    """Read both timelines from a single comparison visit. Older traces lack these markers."""
    markers = ('saveSubmit', 'saveScheduled', 'saveWorker', 'saveOpened')
    if not any(row[1] in markers for row in events):
        return None
    if not saving or [e[0] for e in events] != sorted(e[0] for e in events):
        raise ValueError('unexpected save markers or clock')

    def index(name):
        i, = [i for i, row in enumerate(events) if row[1] == name]
        return i

    start, submit, scheduled, returned, worker, opened, encode, callback = map(
        index, ('save', 'saveSubmit', 'saveScheduled', 'saveReturned', 'saveWorker', 'saveOpened',
                'encodeBegin', 'callback'))
    joined, = [i for i in range(start, submit) if events[i][1] == 'joinEnd']
    if not (start < joined < submit < scheduled < returned < callback
            and submit < worker < opened < encode < callback):
        raise ValueError('inconsistent save scheduling markers')

    def times(*positions):
        return [events[i][0] for i in positions]

    gui = span(times(joined, submit, scheduled, returned), ('prepare', 'schedule', 'return'))
    task = span(times(submit, worker, opened, encode), ('start', 'open', 'encoder'))
    # The worker may start before setFuture or even QtConcurrent::run returns.
    return dict(guiUs=gui, workerUs=task, workerFromReturnUs=events[worker][0] - events[returned][0])


def first_paint(stream, names):
    begin = next((i for i, row in enumerate(stream) if row['name'] in names), None)
    if begin is None:
        return None
    end = next((r for r in stream[begin+1:] if r['name'] in ('padDone', 'padPaint')), None)
    if not end or end['name'] != 'padDone':
        raise ValueError('incomplete pad paint')
    return stream[begin]['us'], end['us']


def opening(stream, expect_image):
    """The first outline can be painted while the debounce timer is running."""
    action = stream[0]
    first = first_paint(stream, ('map', 'image'))
    image = first_paint(stream, ('image',))
    if action['name'] != 'open' or not first or bool(image) != expect_image:
        raise ValueError('missing or unexpected navigation paint')
    start = action['us']
    result = dict(serial=action['serial'], startUs=start, mapUs=first[0]-start, mapDoneUs=first[1]-start)
    chain = [event for event in stream if event['name'] in NAVIGATION]
    if not image:
        if chain:
            raise ValueError('unexpected navigation readback')
        return result
    if tuple(e['name'] for e in chain) != NAVIGATION:
        raise ValueError('incomplete navigation readback')
    requests = {e['value'] for e in chain if e['name'] in REQUEST}
    if len(requests) != 1 or min(requests) <= 0 or any(e['serial'] != action['serial'] for e in chain):
        raise ValueError('navigation reply from another request')
    points = [start, *(e['us'] for e in chain), *image]
    phases = span(points, STAGES)
    result.update(request=requests.pop(), imageUs=image[0]-start, imageDoneUs=image[1]-start,
                  stagesUs=phases)
    return result


def comparison(moves, events):
    """Use only the first matching composition inside the same input serial."""
    results = []
    for move in moves:
        stream = events[move['serial']]
        row = dict(serial=move['serial'], column=move['value'], dispatchUs=move['us'])
        results.append(row)
        target = next((i for i, r in enumerate(stream) if r['name'] == 'column'), None)
        if target is None:
            row['missing'] = 'column'
            continue
        if stream[target]['value'] != move['value']:
            raise ValueError('wrong divider column')
        row['columnUs'] = stream[target]['us']
        before = [r for r in stream[:target] if r['name'] == 'referencePaint']
        if not before:
            raise ValueError('missing reference paint')
        points = [move['us'], before[-1]['us'], row['columnUs']]
        cursor = target + 1
        for name in ('referenceDone', 'dividerPaint', 'dividerDone', 'compose', 'swap'):
            index = next((j for j in range(cursor, len(stream)) if stream[j]['name'] == name), None)
            if index is None:
                row['missing'] = name
                break
            if any(r['name'] in ('compose', 'swap', 'column') for r in stream[cursor:index]):
                raise ValueError('unrelated composition before divider')
            points.append(stream[index]['us'])
            cursor = index + 1
        else:
            row['swapUs'] = points[-1]
            row['responseUs'] = row['swapUs'] - row['dispatchUs']
            if len(results) > 1 and 'swapUs' in results[-2]:
                previous = results[-2]
                if previous['swapUs'] > row['dispatchUs']:
                    raise ValueError('previous swap crosses an input boundary')
                row['swapGapUs'] = row['swapUs'] - previous['swapUs']
                row['afterSwapUs'] = row['dispatchUs'] - previous['swapUs']
            row['stagesUs'] = span(points, ('toReference', 'reference', 'return', 'toDivider',
                                            'divider', 'toCompose', 'compose'))
    if sum('swapUs' in r for r in results) < 2:
        raise ValueError('missing complete divider compositions')
    return results
