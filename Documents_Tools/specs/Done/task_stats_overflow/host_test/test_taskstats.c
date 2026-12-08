/*
 * Host test T3 of the spec task_stats_overflow.
 * Runs taskStats() and systemStats() of CM4/application/source/taskstats.c on the PC,
 * with fake task data, and checks the guard bytes after the output buffer.
 * Build with -DTSO_API_NEW for the fixed functions (buffer length parameter).
 */
#include <stdio.h>
#include <string.h>
#include "task.h"
#include "NetworkBufferManagement.h"
#include "eth_counters.h"

#include "../../../../../CM4/application/source/taskstats.c"

#ifndef TSO_API_NEW
void systemStats( char * pcWriteBuffer );   /* not in the old header */
#endif

/* Task names and run times (0.1 ms) from the T6 log of fw/firmware-update (19 tasks). */
static const struct { const char *name; char st; unsigned pri, stack, num; uint64_t rt; } xReal[] = {
    { "[A] TCP CLI",     'X', 5, 291, 15, 2 },
    { "IDLE",            'R', 0, 51, 12, 613869 },
    { "Tmr Svc",         'B', 10, 85, 13, 1032 },
    { "[A] ANA Board",   'B', 2, 103, 7, 218 },
    { "EMAC-task",       'B', 12, 187, 14, 1254 },
    { "IP-task",         'B', 11, 236, 1, 2871 },
    { "[A] LED1",        'B', 12, 41, 2, 1 },
    { "[A] LED2",        'B', 12, 41, 3, 1 },
    { "[A] FW Update",   'B', 1, 295, 10, 18806 },
    { "[DS] UDP",        'B', 6, 40, 17, 3 },
    { "[A] ADC Cal",     'B', 3, 161, 8, 0 },
    { "[A] USB Info",    'S', 1, 361, 4, 0 },
    { "[A] TCP DEBUG C", 'B', 8, 419, 19, 0 },
    { "[A] Log Dump",    'B', 2, 155, 18, 1 },
    { "[A] SDCard Logg", 'S', 12, 536, 11, 1010 },
    { "[A] USB CLI",     'B', 1, 605, 5, 0 },
    { "[A] Flash store", 'B', 1, 389, 9, 135486 },
    { "[DS] TCP",        'B', 6, 41, 16, 170 },
    { "[A] Supervisor",  'B', 7, 57, 6, 1210 },
};
#define REAL_COUNT ( sizeof( xReal ) / sizeof( xReal[ 0 ] ) )

static unsigned uxTasks;          /* number of fake tasks for this case */
static char cNames[ 64 ][ 16 ];

UBaseType_t uxTaskGetNumberOfTasks( void ) { return uxTasks; }
size_t xPortGetFreeHeapSize( void ) { return 143416; }
size_t xPortGetMinimumEverFreeHeapSize( void ) { return 141864; }
float fGetRunTimeCounterValueInSeconds( void ) { return 77.4567f; }
UBaseType_t uxGetNumberOfFreeNetworkBuffers( void ) { return 48; }
UBaseType_t uxGetMinimumFreeNetworkBuffers( void ) { return 43; }
BaseType_t FreeRTOS_CLIRegisterCommand( const CLI_Command_Definition_t *p ) { ( void ) p; return pdTRUE; }
void vEthCountersGet( eth_counters_t *p )
{
    memset( p, 0, sizeof( *p ) );
    p->rx_frames = 4294967295u; p->tx_frames = 4294967295u; p->tx_wait_max_ms = 12;
}

/* Master has 18 tasks: the list without "[A] FW Update". Above 19, add dummy tasks. */
UBaseType_t uxTaskGetSystemState( TaskStatus_t *px, UBaseType_t uxSize, configRUN_TIME_COUNTER_TYPE *pulTotal )
{
    unsigned i, n = 0;
    uint64_t total = 0;

    for( i = 0; ( n < uxSize ) && ( n < uxTasks ); i++ )
    {
        if( i < REAL_COUNT )
        {
            if( ( uxTasks == 18 ) && ( strcmp( xReal[ i ].name, "[A] FW Update" ) == 0 ) ) continue;
            px[ n ].pcTaskName = xReal[ i ].name;
            px[ n ].eCurrentState = ( xReal[ i ].st == 'X' ) ? eRunning : ( xReal[ i ].st == 'R' ) ? eReady :
                                    ( xReal[ i ].st == 'S' ) ? eSuspended : eBlocked;
            px[ n ].uxCurrentPriority = xReal[ i ].pri;
            px[ n ].usStackHighWaterMark = ( uint16_t ) xReal[ i ].stack;
            px[ n ].xTaskNumber = xReal[ i ].num;
            px[ n ].ulRunTimeCounter = xReal[ i ].rt;
        }
        else
        {
            snprintf( cNames[ n ], sizeof( cNames[ n ] ), "TSO dummy %u", i );
            px[ n ].pcTaskName = cNames[ n ];
            px[ n ].eCurrentState = eBlocked;
            px[ n ].uxCurrentPriority = 0;
            px[ n ].usStackHighWaterMark = 100;
            px[ n ].xTaskNumber = i + 1;
            px[ n ].ulRunTimeCounter = 0;
        }
        total += px[ n ].ulRunTimeCounter;
        n++;
    }
    *pulTotal = total;
    return n;
}

#define GUARD_BYTE 0xA5
static char cArena[ 16384 ];

/* One case: fill the arena with the guard byte, write into the first xLen bytes, check the rest. */
static int prvCase( const char *pcWhat, unsigned uxN, size_t xLen, FILE *pxRef )
{
    size_t i, xWritten, xBad = 0;
    const char *pcLast;

    uxTasks = uxN;
    memset( cArena, GUARD_BYTE, sizeof( cArena ) );
#ifdef TSO_API_NEW
    if( pcWhat[ 0 ] == 't' ) taskStats( cArena, xLen ); else systemStats( cArena, xLen );
#else
    if( pcWhat[ 0 ] == 't' ) taskStats( cArena ); else systemStats( cArena );
#endif
    xWritten = strlen( cArena ) + 1;   /* with the end byte */
    for( i = xLen; i < sizeof( cArena ); i++ )
    {
        if( ( unsigned char ) cArena[ i ] != GUARD_BYTE ) xBad++;
    }
    /* The last line of the output. */
    pcLast = cArena;
    for( i = 0; ( cArena[ i ] != 0 ) && ( cArena[ i + 1 ] != 0 ); i++ )
    {
        if( cArena[ i ] == '\n' ) pcLast = &cArena[ i + 1 ];
    }
    printf( "%-11s tasks=%2u len=%5zu written=%5zu guard=%s last=\"%.24s\"\n", pcWhat, uxN, xLen, xWritten,
            ( xBad == 0 ) ? "ok     " : "CHANGED", pcLast[ 0 ] ? strtok( ( char * ) pcLast, "\r\n" ) : "" );
    if( pxRef != NULL )
    {
        /* Reference text for R5: re-run, because strtok changed the arena. */
        memset( cArena, GUARD_BYTE, sizeof( cArena ) );
#ifdef TSO_API_NEW
        if( pcWhat[ 0 ] == 't' ) taskStats( cArena, xLen ); else systemStats( cArena, xLen );
#else
        if( pcWhat[ 0 ] == 't' ) taskStats( cArena ); else systemStats( cArena );
#endif
        fprintf( pxRef, "=== %s %u\n%s", pcWhat, uxN, cArena );
    }
    return ( xBad == 0 ) ? 0 : 1;
}

int main( int argc, char **argv )
{
    static const unsigned uxCounts[] = { 18, 19, 40 };
    static const size_t xLens[] = { 2048, 1024, 300, 64 };
    FILE *pxRef = ( argc > 1 ) ? fopen( argv[ 1 ], "w" ) : NULL;
    unsigned c, l;
    int lFail = 0;

    for( c = 0; c < 3; c++ )
    {
        /* Full text with a large buffer, for the R5 comparison (40 tasks fits in 4 096 bytes). */
        lFail += prvCase( "task-stats", uxCounts[ c ], 4096, pxRef );
        for( l = 0; l < 4; l++ ) lFail += prvCase( "task-stats", uxCounts[ c ], xLens[ l ], NULL );
    }
    lFail += prvCase( "sys-stats", 19, 4096, pxRef );
    for( l = 0; l < 4; l++ ) lFail += prvCase( "sys-stats", 19, xLens[ l ], NULL );
    if( pxRef != NULL ) fclose( pxRef );
    printf( "cases with changed guard bytes: %d\n", lFail );
    return lFail ? 1 : 0;
}
