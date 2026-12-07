#include "astra_h_display.h"

#define ID_TO_DISPLAY   0x6C1u
#define ID_FROM_DISPLAY 0x2C1u
#define ID_RAISE_PERIODIC 0x691u

/* Recorded from the working Raise box on the bench (captures/bench2_can.log). */
#define RAISE_PERIODIC_MS 3000u
#define RAISE_ANNOUNCED_LENGTH 0x42u
#define RAISE_TEXT_INDEX 25u /* the W of WELCOME! */
static const uint8_t RAISE_PERIODIC_DATA[8] = { 0x41, 0x00, 0x60, 0x0D, 0x82, 0x00, 0x40, 0x4E };
/* Copied byte for byte: the end does not parse as display fields, so it is left alone. */
static const uint8_t RAISE_MESSAGE[] = {
    0x40, 0x00, 0x3F, 0x03, 0x10, 0x18,
    0x00, 0x1B, 0x00, 0x5B, 0x00, 0x66, 0x00,
    0x53, 0x00, 0x5F, 0x00, 0x67, 0x00, 0x6D,
    0x00, 0x20, 0x00, 0x20, 0x00, 0x57, 0x00,
    0x45, 0x00, 0x4C, 0x00, 0x43, 0x00, 0x4F,
    0x00, 0x4D, 0x00, 0x45, 0x00, 0x21, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20,
    0x64, 0x00, 0x6D, 0x00, 0x20, 0x00, 0x4D,
    0x00, 0x41, 0x00, 0x4E, 0x00, 0x21, 0x00,
};

/* Message header. The radio capture uses command 0xC0; EHU32 writes text with 0x40. */
#define COMMAND_WRITE_TEXT 0x40u
#define COMMAND_RADIO_CAPTURE 0xC0u
#define TYPE_FM_RADIO      0x01u
#define TYPE_MAIN_AUDIO    0x03u
#define FIELD_STATION      0x01u
#define FIELD_FREQUENCY    0x02u
#define FIELD_SCAN         0x03u
#define FIELD_TITLE        0x10u
#define FIELD_ALBUM        0x11u
#define FIELD_ARTIST       0x12u

#define MESSAGE_MAX 128u
#define FIRST_FRAME_DATA 6u
#define NEXT_FRAME_DATA  7u

#define START_DELAY_MS      3000u /* let the car finish waking up */
#define REFRESH_PERIOD_MS   5000u /* the display clears unused fields after a while */
#define FLOW_TIMEOUT_MS      200u /* the display normally answers in a few ms */
#define TRANSMIT_TIMEOUT_MS  500u
#define MAX_FAILURES           5u
/* Startup message: the key has to be off this long before it is shown again. Cranking
 * reads as "off" for about a second and must not repeat it. */
#define SHOW_AGAIN_AFTER_OFF_MS 5000u

#define FC_CONTINUE 0x30u
#define FC_WAIT     0x31u

typedef enum {
    STATE_IDLE = 0,
    STATE_WAIT_FLOW,
    STATE_SENDING
} state_t;

static struct {
    const char *text;
    bool     experiment;
    bool     raise_format;
    bool     once;        /* startup message: send it once per key-on, then stay silent */
    bool     shown;
    uint32_t off_since_ms;
    bool     periodic_sent_once;
    uint32_t last_periodic_ms;
    unsigned variant;
    uint8_t  message[MESSAGE_MAX];
    size_t   length;
    size_t   announced_length;
    size_t   sent;
    state_t  state;
    uint8_t  sequence;
    uint8_t  block_size;
    uint8_t  block_count;
    uint8_t  min_gap_ms;
    bool     sent_once;
    bool     allowed;
    bool     stopped;
    uint8_t  failures;
    uint32_t allowed_since_ms;
    uint32_t last_attempt_ms;
    uint32_t last_frame_ms;
    uint32_t deadline_ms;
} s;

volatile astra_h_display_diag_t g_display_diag;

/* ---- Building messages --------------------------------------------------- */

static size_t text_length(const char *text)
{
    size_t length = 0u;
    while (text[length] != '\0') {
        length++;
    }
    return length;
}

size_t astra_h_display_build(const astra_h_display_field_t *fields, size_t field_count,
                             uint8_t command, uint8_t message_type,
                             uint8_t *out, size_t out_size)
{
    size_t pos = 4u;

    if (out_size < pos) {
        return 0u;
    }
    out[0] = command;
    out[1] = 0x00u;
    out[3] = message_type;

    for (size_t f = 0u; f < field_count; f++) {
        size_t chars = text_length(fields[f].text);
        if (chars > 0xFFu || pos + 2u + chars * 2u > out_size) {
            return 0u;
        }
        out[pos++] = fields[f].id;
        out[pos++] = (uint8_t)chars;
        for (size_t c = 0u; c < chars; c++) {
            uint8_t ch = (uint8_t)fields[f].text[c];
            /* An unsupported character can stop the rest of its line displaying. */
            bool usable = (ch >= 0x20u && ch <= 0x7Eu) || ch == 0x1Bu;
            out[pos++] = 0x00u; /* UTF-16, high byte first */
            out[pos++] = usable ? ch : (uint8_t)'?';
        }
    }

    if (pos - 3u > 0xFFu) {
        return 0u;
    }
    out[2] = (uint8_t)(pos - 3u);
    return pos;
}

/* One line of text in the first field, and the other two cleared. */
static size_t build_one_line(uint8_t command, uint8_t message_type, const uint8_t ids[3], bool centered,
                             const char *text, uint8_t *out, size_t out_size)
{
    /* The escape sequence means "centered", and counts as characters in the line. */
    static const char CENTERED[] = "\x1B[cm";
    char title[sizeof(CENTERED) + ASTRA_H_DISPLAY_MAX_TEXT];
    size_t chars = text_length(text);
    size_t prefix = centered ? sizeof(CENTERED) - 1u : 0u;

    if (chars == 0u || chars > ASTRA_H_DISPLAY_MAX_TEXT) {
        return 0u;
    }
    for (size_t i = 0u; i < prefix; i++) {
        title[i] = CENTERED[i];
    }
    for (size_t i = 0u; i <= chars; i++) {
        title[prefix + i] = text[i];
    }

    /* A single space is how an unused line is cleared. */
    astra_h_display_field_t fields[] = {
        { ids[0], title },
        { ids[1], " " },
        { ids[2], " " },
    };
    size_t length = astra_h_display_build(fields, 3u, command, message_type, out, out_size);

    /* Displays are reported to ignore a message whose last frame is exactly full,
     * so make it two bytes longer in that case. */
    if (length != 0u && (length - FIRST_FRAME_DATA) % NEXT_FRAME_DATA == 0u) {
        fields[2].text = "  ";
        length = astra_h_display_build(fields, 3u, command, message_type, out, out_size);
    }
    return length;
}

size_t astra_h_display_build_text(const char *text, uint8_t *out, size_t out_size)
{
    static const uint8_t IDS[3] = { FIELD_TITLE, FIELD_ALBUM, FIELD_ARTIST };
    return build_one_line(COMMAND_WRITE_TEXT, TYPE_MAIN_AUDIO, IDS, true, text, out, out_size);
}

/*
 * Experiment formats, numbered 1 to 5 on screen:
 *   1 EHU32's exact layout: left-aligned title, small empty lines, length byte + 1
 *   2 EHU32's framing with only the title line
 *   3 EHU32's framing in the radio station message
 *   4 the published radio capture's exact layout and framing
 *   5 the radio capture's framing with only the title line
 * EHU32's length byte is one higher than the bytes actually sent; the unused slot
 * in the last frame covers the difference.
 */
static const uint8_t VARIANT_LENGTH_EXTRA[ASTRA_H_DISPLAY_VARIANTS] = { 1u, 1u, 1u, 0u, 0u };

size_t astra_h_display_variant_length_extra(unsigned variant)
{
    return variant < ASTRA_H_DISPLAY_VARIANTS ? VARIANT_LENGTH_EXTRA[variant] : 0u;
}

size_t astra_h_display_build_variant(unsigned variant, const char *text, uint8_t *out, size_t out_size)
{
    static const char LEFT[] = "\x1B[fS_gm";
    static const char SMALL_EMPTY[] = "\x1B[fS_dm ";
    static const char SMALL_EMPTY_PADDED[] = "\x1B[fS_dm  ";
    /* Prefix + text + number + a possible padding space + terminator. */
    char line[sizeof(LEFT) + ASTRA_H_DISPLAY_MAX_TEXT + 3u];
    size_t chars = text_length(text);
    size_t pos = 0u;

    if (variant >= ASTRA_H_DISPLAY_VARIANTS || chars == 0u || chars + 1u > ASTRA_H_DISPLAY_MAX_TEXT) {
        return 0u;
    }
    for (size_t i = 0u; i < sizeof(LEFT) - 1u; i++) {
        line[pos++] = LEFT[i];
    }
    /* Variant 3 goes in a station-name field, which the capture never shows formatted. */
    if (variant == 2u) {
        pos = 0u;
    }
    for (size_t i = 0u; i < chars; i++) {
        line[pos++] = text[i];
    }
    line[pos++] = (char)('1' + variant);
    line[pos] = '\0';

    astra_h_display_field_t fields[5];
    size_t count;
    uint8_t command = COMMAND_WRITE_TEXT;
    uint8_t message_type = TYPE_MAIN_AUDIO;
    const char **last_text;

    switch (variant) {
    case 0u:
        fields[0] = (astra_h_display_field_t){ FIELD_TITLE, line };
        fields[1] = (astra_h_display_field_t){ FIELD_ALBUM, SMALL_EMPTY };
        fields[2] = (astra_h_display_field_t){ FIELD_ARTIST, SMALL_EMPTY };
        count = 3u;
        break;
    case 1u:
    case 4u:
        fields[0] = (astra_h_display_field_t){ FIELD_TITLE, line };
        count = 1u;
        command = variant == 4u ? COMMAND_RADIO_CAPTURE : COMMAND_WRITE_TEXT;
        break;
    case 2u:
        fields[0] = (astra_h_display_field_t){ FIELD_STATION, line };
        fields[1] = (astra_h_display_field_t){ FIELD_FREQUENCY, " " };
        fields[2] = (astra_h_display_field_t){ FIELD_SCAN, " " };
        count = 3u;
        message_type = TYPE_FM_RADIO;
        break;
    default:
        fields[0] = (astra_h_display_field_t){ 0x01u, " " };
        fields[1] = (astra_h_display_field_t){ 0x23u, text };
        fields[2] = (astra_h_display_field_t){ FIELD_TITLE, line };
        fields[3] = (astra_h_display_field_t){ FIELD_ALBUM, " " };
        fields[4] = (astra_h_display_field_t){ FIELD_ARTIST, " " };
        count = 5u;
        command = COMMAND_RADIO_CAPTURE;
        break;
    }

    size_t length = astra_h_display_build(fields, count, command, message_type, out, out_size);

    /* Keep a free byte in the last frame: see astra_h_display_build_text. */
    if (length != 0u && (length - FIRST_FRAME_DATA) % NEXT_FRAME_DATA == 0u) {
        last_text = &fields[count - 1u].text;
        if (count == 1u) {
            line[pos++] = ' ';
            line[pos] = '\0';
        } else if (variant == 0u) {
            *last_text = SMALL_EMPTY_PADDED;
        } else {
            *last_text = "  ";
        }
        length = astra_h_display_build(fields, count, command, message_type, out, out_size);
    }

    if (length != 0u && VARIANT_LENGTH_EXTRA[variant] != 0u) {
        out[2] = (uint8_t)(out[2] + VARIANT_LENGTH_EXTRA[variant]);
    }
    return length;
}

size_t astra_h_display_build_raise(const char *text, uint8_t *out, size_t out_size)
{
    size_t chars = text_length(text);

    if (chars == 0u || chars > ASTRA_H_DISPLAY_RAISE_MAX_TEXT || out_size < sizeof(RAISE_MESSAGE)) {
        return 0u;
    }
    for (size_t i = 0u; i < sizeof(RAISE_MESSAGE); i++) {
        out[i] = RAISE_MESSAGE[i];
    }
    for (size_t i = 0u; i < ASTRA_H_DISPLAY_RAISE_MAX_TEXT; i++) {
        uint8_t ch = i < chars ? (uint8_t)text[i] : (uint8_t)' ';
        out[RAISE_TEXT_INDEX + i * 2u] = (ch >= 0x20u && ch <= 0x7Eu) ? ch : (uint8_t)'?';
    }
    return sizeof(RAISE_MESSAGE);
}

/* ---- Sending ------------------------------------------------------------- */

static bool send_first_frame(void)
{
    can_frame_t frame = { 0 };

    frame.id = ID_TO_DISPLAY;
    frame.dlc = 8u;
    frame.data[0] = 0x10u;
    frame.data[1] = (uint8_t)s.announced_length;
    for (size_t i = 0u; i < FIRST_FRAME_DATA; i++) {
        frame.data[2u + i] = s.message[i];
    }
    return hal_can_transmit(&frame);
}

static bool send_next_frame(void)
{
    can_frame_t frame = { 0 };

    frame.id = ID_TO_DISPLAY;
    frame.dlc = 8u;
    frame.data[0] = (uint8_t)(0x20u | s.sequence);
    for (size_t i = 0u; i < NEXT_FRAME_DATA && s.sent + i < s.length; i++) {
        frame.data[1u + i] = s.message[s.sent + i];
    }
    return hal_can_transmit(&frame);
}

static void transfer_failed(void)
{
    hal_can_abort_transmit();
    s.state = STATE_IDLE;
    s.failures++;
    g_display_diag.failures++;
    if (s.failures >= MAX_FAILURES) {
        s.stopped = true;
        g_display_diag.stopped = 1u;
    }
}

static void on_frame(const can_frame_t *frame, uint32_t now_ms)
{
    if (frame->extended || frame->rtr) {
        return;
    }

    if (frame->id == ID_TO_DISPLAY || frame->id == ID_RAISE_PERIODIC) {
        /* Our own frames are never received back, so this is another node, such
         * as a factory radio. It owns the display: back off until the next boot. */
        if (s.state != STATE_IDLE) {
            hal_can_abort_transmit();
        }
        s.state = STATE_IDLE;
        s.stopped = true;
        g_display_diag.other_sender++;
        g_display_diag.stopped = 1u;
        return;
    }

    if (frame->id != ID_FROM_DISPLAY || s.state != STATE_WAIT_FLOW || frame->dlc < 3u) {
        return;
    }
    g_display_diag.flow_replies++;

    switch (frame->data[0]) {
    case FC_CONTINUE:
        s.block_size = frame->data[1];
        s.block_count = 0u;
        /* Values above 127 are microseconds or reserved: 1 ms is always enough
         * for the former, and the longest legal gap covers the latter. */
        if (frame->data[2] <= 0x7Fu) {
            s.min_gap_ms = frame->data[2];
        } else {
            s.min_gap_ms = (frame->data[2] >= 0xF1u && frame->data[2] <= 0xF9u) ? 1u : 0x7Fu;
        }
        s.state = STATE_SENDING;
        s.last_frame_ms = now_ms - (uint32_t)s.min_gap_ms; /* first frame may go at once */
        s.deadline_ms = now_ms + TRANSMIT_TIMEOUT_MS;
        break;
    case FC_WAIT:
        s.deadline_ms = now_ms + FLOW_TIMEOUT_MS;
        break;
    default:
        transfer_failed(); /* overflow/abort, or not a flow-control frame at all */
        break;
    }
}

static void service_transfer(uint32_t now_ms)
{
    if ((int32_t)(now_ms - s.deadline_ms) > 0) {
        transfer_failed();
        return;
    }
    if (s.state != STATE_SENDING || now_ms - s.last_frame_ms < s.min_gap_ms) {
        return;
    }
    if (!send_next_frame()) {
        return; /* all mailboxes busy: try again on the next pass */
    }

    s.last_frame_ms = now_ms;
    s.sent += NEXT_FRAME_DATA;
    s.sequence = (uint8_t)((s.sequence + 1u) & 0x0Fu);
    s.deadline_ms = now_ms + TRANSMIT_TIMEOUT_MS;

    if (s.sent >= s.length) {
        s.state = STATE_IDLE;
        s.failures = 0u;
        s.shown = true;
        g_display_diag.completed++;
    } else if (s.block_size != 0u && ++s.block_count >= s.block_size) {
        s.state = STATE_WAIT_FLOW;
        s.deadline_ms = now_ms + FLOW_TIMEOUT_MS;
    }
}

static void send_raise_periodic(uint32_t now_ms)
{
    can_frame_t frame = { 0 };

    if (!s.raise_format || (s.periodic_sent_once && now_ms - s.last_periodic_ms < RAISE_PERIODIC_MS)) {
        return;
    }
    frame.id = ID_RAISE_PERIODIC;
    frame.dlc = 8u;
    for (size_t i = 0u; i < sizeof(RAISE_PERIODIC_DATA); i++) {
        frame.data[i] = RAISE_PERIODIC_DATA[i];
    }
    if (hal_can_transmit(&frame)) {
        s.periodic_sent_once = true;
        s.last_periodic_ms = now_ms;
    }
}

static void tick(const vehicle_state_t *state, bool bus_active, uint32_t now_ms)
{
    if (s.length == 0u) {
        return;
    }

    /* Never be the node that keeps a sleeping car's bus awake. Only transmit while the
     * car itself reports the key on: an unknown ignition (just woken, or its frame gone
     * quiet) is treated as off. */
    bool key_on = state->ignition == VEHICLE_IGN_ON || state->ignition == VEHICLE_IGN_RUNNING;
    if (!bus_active || !key_on) {
        if (s.allowed) {
            /* Drop a message halfway through and anything still waiting in a mailbox,
             * so no frame goes out, or keeps retrying, once the car is off. */
            hal_can_abort_transmit();
            s.state = STATE_IDLE;
            s.allowed = false;
            s.off_since_ms = now_ms;
        } else if (s.shown && now_ms - s.off_since_ms >= SHOW_AGAIN_AFTER_OFF_MS) {
            s.shown = false;
        }
        return;
    }

    if (s.stopped) {
        return;
    }
    if (s.state != STATE_IDLE) {
        service_transfer(now_ms);
        return;
    }
    if (s.once && s.shown) {
        s.allowed = true;
        return; /* the startup message is out: nothing more until the next key-on */
    }
    if (!s.allowed) {
        s.allowed = true;
        s.allowed_since_ms = now_ms;
    }
    if (now_ms - s.allowed_since_ms < START_DELAY_MS) {
        return;
    }
    send_raise_periodic(now_ms);
    if (s.sent_once && now_ms - s.last_attempt_ms < REFRESH_PERIOD_MS) {
        return;
    }
    if (s.experiment) {
        size_t length = astra_h_display_build_variant(s.variant, s.text, s.message, sizeof(s.message));
        if (length == 0u) {
            return;
        }
        s.length = length;
        s.announced_length = length + astra_h_display_variant_length_extra(s.variant);
    }
    if (!send_first_frame()) {
        return; /* in listen-only mode this is always the case */
    }

    if (s.experiment) {
        s.variant = (s.variant + 1u) % ASTRA_H_DISPLAY_VARIANTS;
    }
    g_display_diag.attempts++;
    s.sent_once = true;
    s.last_attempt_ms = now_ms;
    s.sent = FIRST_FRAME_DATA;
    s.sequence = 1u;
    s.state = STATE_WAIT_FLOW;
    s.deadline_ms = now_ms + FLOW_TIMEOUT_MS;
}

static void init(void)
{
    const char *text = s.text;
    bool experiment = s.experiment;
    bool raise_format = s.raise_format;
    bool once = s.once;
    static const uint8_t EMPTY[sizeof(s)];
    uint8_t *raw = (uint8_t *)&s;

    for (size_t i = 0u; i < sizeof(s); i++) {
        raw[i] = EMPTY[i];
    }
    s.text = text;
    s.experiment = experiment;
    s.raise_format = raise_format;
    s.once = once;
    if (raise_format) {
        s.length = text != NULL ? astra_h_display_build_raise(text, s.message, sizeof(s.message)) : 0u;
        s.announced_length = RAISE_ANNOUNCED_LENGTH;
    } else if (experiment) {
        s.length = text != NULL ? astra_h_display_build_variant(0u, text, s.message, sizeof(s.message)) : 0u;
        s.announced_length = s.length + astra_h_display_variant_length_extra(0u);
    } else {
        s.length = text != NULL ? astra_h_display_build_text(text, s.message, sizeof(s.message)) : 0u;
        s.announced_length = s.length;
    }
}

static const vehicle_output_t OUTPUT = {
    .name = "astra_h_display",
    .init = init,
    .on_frame = on_frame,
    .tick = tick,
};

const vehicle_output_t *astra_h_display_output(const char *text)
{
    s.text = text;
    s.experiment = false;
    s.raise_format = false;
    s.once = false;
    return &OUTPUT;
}

const vehicle_output_t *astra_h_display_output_raise(const char *text)
{
    s.text = text;
    s.experiment = false;
    s.raise_format = true;
    s.once = false;
    return &OUTPUT;
}

const vehicle_output_t *astra_h_display_output_raise_startup(const char *text)
{
    s.text = text;
    s.experiment = false;
    s.raise_format = true;
    s.once = true;
    return &OUTPUT;
}

const vehicle_output_t *astra_h_display_output_experiment(const char *text)
{
    s.text = text;
    s.experiment = true;
    s.raise_format = false;
    s.once = false;
    return &OUTPUT;
}

bool astra_h_display_stopped(void)
{
    return s.stopped;
}
