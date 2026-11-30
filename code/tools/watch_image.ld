/* Record the linked origin directly after the STM32WB5M interrupt vectors.
 * Both the normal application and the direct recovery build use this script.
 */
SECTIONS
{
  .watch_image :
  {
    LONG(0x31575045) /* "EPW1" */
    LONG(ADDR(.isr_vector))
  }
}
INSERT AFTER .isr_vector;

ASSERT(ADDR(.watch_image) - ADDR(.isr_vector) == 0x13C,
       "watch image identity must immediately follow the 79 vector words")
