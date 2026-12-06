// Request and response both use word 1 as idempotency key. RX_FEED can have several
// chunks in flight and acknowledges the cumulative staged offset in word 2.
#define RX_MAGIC 0x524c5831
#define RX_REPLY 0x524c5832
#define RX_PIN 1
#define RX_READ 2
#define RX_UNPIN 3
// Positive result only when a save request marked its pinned revision clean.
#define RX_UNPIN_SAVED 0x524c5953
#define RX_LOAD 4
#define RX_WRITE 5
#define RX_COMMIT 6
#define RX_ABORT 7
#define RX_PEAK 9
#define RX_PEAKS 10
#define RX_FEED 11
#define RX_FEED_READY 0x524c5946
#define RX_FEED_FRAMES 9
#define RX_FEED_CHECK 14
#define RX_PEAK_FRAMES 256
#define RX_FRAMES 10
#define RX_WORDS 16
