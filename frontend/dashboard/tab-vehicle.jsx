/* ============================================================
   Sentinel-AI — Vehicle Entry / Exit
   UI only — no API / backend logic
   ============================================================ */

(() => {

  const {
    useState,
    useMemo,
    useEffect
  } = React;

  const PAGE_SIZE = 10;


  /* ============================================================
     MAIN COMPONENT
     ============================================================ */

  const VehicleEntryExit = ({
    sessions = []
  }) => {

    const [statusFilter, setStatusFilter] =
      useState('all');

    const [selectedId, setSelectedId] =
      useState(null);

    const [page, setPage] =
      useState(1);

    const [calendarOpen, setCalendarOpen] =
      useState(false);

    const [fromDate, setFromDate] =
      useState('');

    const [toDate, setToDate] =
      useState('');

    const [draftFromDate, setDraftFromDate] =
      useState('');

    const [draftToDate, setDraftToDate] =
      useState('');


    /* ==========================================================
       HELPERS
       ========================================================== */

    const getKey = (item, index = 0) => {

      return (
        item.id ||
        item.session_id ||
        `${item.plate_number || item.license_plate || 'vehicle'}-${item.entry_time || index}`
      );

    };


    const getPlate = (item) => {

      return (
        item.plate_number ||
        item.license_plate ||
        '—'
      );

    };


    const getVehicleType = (item) => {

      return (
        item.vehicle_type ||
        item.type ||
        item.vehicle_class ||
        '—'
      );

    };


    const getEntryCamera = (item) => {

      return (
        item.entry_source_name ||
        item.entry_camera_name ||
        item.entry_camera_id ||
        '—'
      );

    };


    const getExitCamera = (item) => {

      return (
        item.exit_source_name ||
        item.exit_camera_name ||
        item.exit_camera_id ||
        '—'
      );

    };


    const isExited = (item) => {

      if (item.exit_time) {
        return true;
      }

      const status = String(
        item.session_status ||
        item.status ||
        ''
      ).toUpperCase();

      return (
        status === 'CLOSED' ||
        status === 'EXITED'
      );

    };


    const formatDateTime = (value) => {

      if (!value) {
        return '—';
      }

      const date = new Date(value);

      if (Number.isNaN(date.getTime())) {
        return '—';
      }

      return date.toLocaleString([], {
        month: 'short',
        day: '2-digit',
        year: 'numeric',
        hour: '2-digit',
        minute: '2-digit'
      });

    };


    const formatDateOnly = (value) => {

      if (!value) {
        return '';
      }

      const date =
        new Date(`${value}T00:00:00`);

      if (Number.isNaN(date.getTime())) {
        return '';
      }

      return date.toLocaleDateString([], {
        month: 'short',
        day: 'numeric',
        year: 'numeric'
      });

    };


    const formatDuration = (item) => {

      if (!isExited(item)) {
        return 'Still inside';
      }

      let seconds =
        Number(item.duration_seconds);


      if (
        !Number.isFinite(seconds) &&
        item.entry_time &&
        item.exit_time
      ) {

        seconds = Math.floor(
          (
            new Date(item.exit_time) -
            new Date(item.entry_time)
          ) / 1000
        );

      }


      if (!Number.isFinite(seconds)) {
        return '—';
      }


      seconds =
        Math.max(
          0,
          Math.floor(seconds)
        );


      const hours =
        Math.floor(seconds / 3600);

      const minutes =
        Math.floor(
          (seconds % 3600) / 60
        );

      const secs =
        seconds % 60;


      if (hours > 0) {
        return `${hours}h ${minutes}m`;
      }

      if (minutes > 0) {
        return `${minutes}m ${secs}s`;
      }

      return `${secs}s`;

    };


    /* ==========================================================
       DATE RANGE LABEL
       ========================================================== */

    const dateRangeLabel = (() => {

      if (!fromDate && !toDate) {
        return 'All Dates';
      }

      if (fromDate && toDate) {

        return (
          `${formatDateOnly(fromDate)} - ${formatDateOnly(toDate)}`
        );

      }

      if (fromDate) {

        return (
          `From ${formatDateOnly(fromDate)}`
        );

      }

      return (
        `Until ${formatDateOnly(toDate)}`
      );

    })();


    /* ==========================================================
       FILTERING
       ========================================================== */

    const filteredSessions =
      useMemo(() => {

        return sessions.filter(item => {

          /*
            Only vehicles that have entered.
          */

          if (!item.entry_time) {
            return false;
          }


          const exited =
            isExited(item);


          /*
            Status filter
          */

          if (
            statusFilter === 'inside' &&
            exited
          ) {
            return false;
          }


          if (
            statusFilter === 'exited' &&
            !exited
          ) {
            return false;
          }


          /*
            Date filter uses entry time.
          */

          const entryTime =
            new Date(item.entry_time);


          if (fromDate) {

            const startDate =
              new Date(
                `${fromDate}T00:00:00`
              );

            if (entryTime < startDate) {
              return false;
            }

          }


          if (toDate) {

            const endDate =
              new Date(
                `${toDate}T23:59:59`
              );

            if (entryTime > endDate) {
              return false;
            }

          }


          return true;

        });

      }, [
        sessions,
        statusFilter,
        fromDate,
        toDate
      ]);


    /* ==========================================================
       RESET PAGE WHEN FILTER CHANGES
       ========================================================== */

    useEffect(() => {

      setPage(1);

    }, [
      statusFilter,
      fromDate,
      toDate
    ]);


    /* ==========================================================
       DO NOT AUTO-SELECT A VEHICLE

       Only clear the current selection if the selected vehicle
       no longer exists after filtering.
       ========================================================== */

    useEffect(() => {

      if (!selectedId) {
        return;
      }


      const exists =
        filteredSessions.some(
          (item, index) =>
            getKey(item, index) ===
            selectedId
        );


      if (!exists) {
        setSelectedId(null);
      }

    }, [
      filteredSessions,
      selectedId
    ]);


    /* ==========================================================
       PAGINATION
       ========================================================== */

    const totalPages =
      Math.max(
        1,
        Math.ceil(
          filteredSessions.length /
          PAGE_SIZE
        )
      );


    const currentPage =
      Math.min(
        page,
        totalPages
      );


    const currentRows =
      filteredSessions.slice(
        (currentPage - 1) * PAGE_SIZE,
        currentPage * PAGE_SIZE
      );


    const paginationPages =
      useMemo(() => {

        if (totalPages <= 5) {

          return Array.from(
            { length: totalPages },
            (_, index) => index + 1
          );

        }


        let start =
          Math.max(
            1,
            currentPage - 2
          );

        let end =
          Math.min(
            totalPages,
            start + 4
          );


        if (end - start < 4) {
          start = Math.max(1, end - 4);
        }


        return Array.from(
          {
            length:
              end - start + 1
          },
          (_, index) =>
            start + index
        );

      }, [
        totalPages,
        currentPage
      ]);


    /* ==========================================================
       SELECTED VEHICLE
       ========================================================== */

    const selected =
      filteredSessions.find(
        (item, index) =>
          getKey(item, index) ===
          selectedId
      ) || null;


    /* ==========================================================
       CALENDAR ACTIONS
       ========================================================== */

    const openCalendar = () => {

      setDraftFromDate(fromDate);
      setDraftToDate(toDate);

      setCalendarOpen(
        previous => !previous
      );

    };


    const applyDateRange = () => {

      setFromDate(draftFromDate);
      setToDate(draftToDate);

      setCalendarOpen(false);

      /*
        If selected record disappears due to date filtering,
        useEffect above will automatically clear it.
      */

    };


    const clearDateRange = () => {

      setDraftFromDate('');
      setDraftToDate('');

      setFromDate('');
      setToDate('');

      setCalendarOpen(false);

    };


    /* ==========================================================
       RENDER
       ========================================================== */

    return (

      <div
        style={{
          width: '100%',
          height: '100%',

          boxSizing: 'border-box',

          padding: '32px',

          overflowY: 'auto',

          background: 'var(--bg-0)'
        }}
      >


        {/* ====================================================
            PAGE HEADER
            ==================================================== */}

        <div
          style={{
            marginBottom: 24
          }}
        >

          <h1
            style={{
              margin: 0,

              fontSize: 27,
              fontWeight: 700,

              color: 'var(--tx)'
            }}
          >
            Vehicle Entry / Exit
          </h1>


          <p
            style={{
              margin: '6px 0 0',

              fontSize: 13,

              color: 'var(--tx-3)'
            }}
          >
            Track vehicles entering and leaving the site.
          </p>

        </div>


        {/* ====================================================
            FILTER BAR
            ==================================================== */}

        <div
          style={{
            display: 'flex',
            alignItems: 'center',

            gap: 12,

            marginBottom: 18,

            flexWrap: 'wrap'
          }}
        >


          {/* ==================================================
              DATE RANGE
              ================================================== */}

          <div
            style={{
              position: 'relative'
            }}
          >

            <button
              type="button"

              onClick={openCalendar}

              style={{
                height: 42,

                minWidth: 275,

                padding: '0 14px',

                display: 'flex',
                alignItems: 'center',

                gap: 10,

                background:
                  'var(--panel)',

                border:
                  '1px solid var(--line)',

                borderRadius: 7,

                color:
                  'var(--tx-2)',

                cursor: 'pointer'
              }}
            >

              <Icon
                name="calendar"
                size={16}

                style={{
                  color:
                    'var(--tx-3)'
                }}
              />


              <span
                style={{
                  fontSize: 12.5,
                  fontWeight: 500
                }}
              >
                {dateRangeLabel}
              </span>


              <Icon
                name="chevdown"
                size={14}

                style={{
                  marginLeft: 'auto',

                  color:
                    'var(--tx-3)',

                  transform:
                    calendarOpen
                      ? 'rotate(180deg)'
                      : 'rotate(0deg)',

                  transition:
                    'transform .2s ease'
                }}
              />

            </button>


            {/* ================================================
                CALENDAR POPOVER
                ================================================ */}

            {calendarOpen && (

              <div
                style={{
                  position: 'absolute',

                  top: 49,
                  left: 0,

                  zIndex: 100,

                  width: 350,

                  padding: 16,

                  boxSizing:
                    'border-box',

                  background:
                    'var(--panel)',

                  border:
                    '1px solid var(--line)',

                  borderRadius: 9,

                  boxShadow:
                    '0 12px 30px rgba(0,0,0,.12)'
                }}
              >

                <div
                  style={{
                    marginBottom: 14,

                    fontSize: 13,
                    fontWeight: 650,

                    color: 'var(--tx)'
                  }}
                >
                  Select Date Range
                </div>


                <div
                  style={{
                    display: 'grid',

                    gridTemplateColumns:
                      '1fr 1fr',

                    gap: 10
                  }}
                >

                  {/* FROM DATE */}

                  <div>

                    <label
                      style={{
                        display: 'block',

                        marginBottom: 6,

                        fontSize: 10.5,
                        fontWeight: 600,

                        color:
                          'var(--tx-3)'
                      }}
                    >
                      FROM
                    </label>


                    <input
                      type="date"

                      value={
                        draftFromDate
                      }

                      max={
                        draftToDate ||
                        undefined
                      }

                      onChange={(e) =>
                        setDraftFromDate(
                          e.target.value
                        )
                      }

                      style={
                        dateInputStyle
                      }
                    />

                  </div>


                  {/* TO DATE */}

                  <div>

                    <label
                      style={{
                        display: 'block',

                        marginBottom: 6,

                        fontSize: 10.5,
                        fontWeight: 600,

                        color:
                          'var(--tx-3)'
                      }}
                    >
                      TO
                    </label>


                    <input
                      type="date"

                      value={
                        draftToDate
                      }

                      min={
                        draftFromDate ||
                        undefined
                      }

                      onChange={(e) =>
                        setDraftToDate(
                          e.target.value
                        )
                      }

                      style={
                        dateInputStyle
                      }
                    />

                  </div>

                </div>


                <div
                  style={{
                    display: 'flex',

                    justifyContent:
                      'flex-end',

                    gap: 8,

                    marginTop: 16,

                    paddingTop: 14,

                    borderTop:
                      '1px solid var(--line-soft)'
                  }}
                >

                  <button
                    type="button"

                    onClick={
                      clearDateRange
                    }

                    style={
                      secondaryButtonStyle
                    }
                  >
                    Clear
                  </button>


                  <button
                    type="button"

                    onClick={
                      applyDateRange
                    }

                    style={
                      primaryButtonStyle
                    }
                  >
                    Apply
                  </button>

                </div>

              </div>

            )}

          </div>


          {/* ==================================================
              VEHICLE STATUS FILTER
              Replaces old "Locations" filter
              ================================================== */}

          <select
            value={
              statusFilter
            }

            onChange={(e) =>
              setStatusFilter(
                e.target.value
              )
            }

            style={{
              height: 42,

              minWidth: 220,

              padding: '0 13px',

              background:
                'var(--panel)',

              border:
                '1px solid var(--line)',

              borderRadius: 7,

              color:
                'var(--tx-2)',

              fontSize: 12.5,

              cursor: 'pointer',

              outline: 'none'
            }}
          >

            <option value="all">
              All Entered Vehicles
            </option>

            <option value="inside">
              Currently Inside
            </option>

            <option value="exited">
              Exited Vehicles
            </option>

          </select>

        </div>


        {/* ====================================================
            MAIN AREA

            IMPORTANT:
            When no vehicle is selected, table takes full width.

            Vehicle Details only appears after clicking a row.
            ==================================================== */}

        <div
          style={{
            display: 'grid',

            gridTemplateColumns:
              selected
                ? 'minmax(0, 1fr) 320px'
                : 'minmax(0, 1fr)',

            gap: 16,

            alignItems: 'stretch'
          }}
        >


          {/* ==================================================
              VEHICLE TABLE
              ================================================== */}

          <div
            style={{
              background:
                'var(--panel)',

              border:
                '1px solid var(--line)',

              borderRadius: 9,

              overflow: 'hidden',

              boxShadow:
                'var(--shadow-sm)'
            }}
          >

            <div
              style={{
                overflowX: 'auto'
              }}
            >

              <table
                style={{
                  width: '100%',

                  borderCollapse:
                    'collapse',

                  tableLayout:
                    'auto'
                }}
              >

                <thead>

                  <tr
                    style={{
                      background:
                        'var(--panel)'
                    }}
                  >

                    <th style={headerStyle}>
                      Plate Number
                    </th>

                    <th style={headerStyle}>
                      Vehicle Type
                    </th>

                    <th style={headerStyle}>
                      Entry Time
                    </th>

                    <th style={headerStyle}>
                      Exit Time
                    </th>

                    <th style={headerStyle}>
                      Entry Camera
                    </th>

                    <th style={headerStyle}>
                      Status
                    </th>

                  </tr>

                </thead>


                <tbody>

                  {currentRows.length === 0 ? (

                    <tr>

                      <td
                        colSpan="6"

                        style={{
                          height: 420,

                          textAlign:
                            'center',

                          color:
                            'var(--tx-3)',

                          fontSize: 12
                        }}
                      >

                        <div
                          style={{
                            display: 'flex',

                            flexDirection:
                              'column',

                            alignItems:
                              'center',

                            justifyContent:
                              'center',

                            gap: 8
                          }}
                        >

                          <Icon
                            name="car"
                            size={25}

                            style={{
                              color:
                                'var(--tx-3)'
                            }}
                          />

                          <span>
                            No vehicle records found.
                          </span>

                        </div>

                      </td>

                    </tr>

                  ) : (

                    currentRows.map(
                      (item, index) => {

                        const absoluteIndex =
                          (
                            currentPage - 1
                          ) *
                          PAGE_SIZE +
                          index;


                        const key =
                          getKey(
                            item,
                            absoluteIndex
                          );


                        const active =
                          selectedId === key;


                        const exited =
                          isExited(item);


                        return (

                          <tr
                            key={key}

                            onClick={() =>
                              setSelectedId(
                                key
                              )
                            }

                            style={{
                              cursor:
                                'pointer',

                              background:
                                active
                                  ? 'rgba(49,95,145,.07)'
                                  : 'transparent',

                              transition:
                                'background .15s ease'
                            }}
                          >

                            {/* PLATE */}

                            <td
                              style={
                                cellStyle
                              }
                            >

                              <span
                                style={{
                                  color:
                                    'var(--tx)',

                                  fontWeight:
                                    600
                                }}
                              >
                                {getPlate(
                                  item
                                )}
                              </span>

                            </td>


                            {/* VEHICLE TYPE */}

                            <td
                              style={
                                cellStyle
                              }
                            >

                              <div
                                style={{
                                  display:
                                    'flex',

                                  alignItems:
                                    'center',

                                  gap: 7
                                }}
                              >

                                <Icon
                                  name="car"
                                  size={14}

                                  style={{
                                    color:
                                      'var(--tx-3)'
                                  }}
                                />


                                <span>
                                  {getVehicleType(
                                    item
                                  )}
                                </span>

                              </div>

                            </td>


                            {/* ENTRY TIME */}

                            <td
                              style={
                                cellStyle
                              }
                            >
                              {formatDateTime(
                                item.entry_time
                              )}
                            </td>


                            {/* EXIT TIME */}

                            <td
                              style={
                                cellStyle
                              }
                            >
                              {formatDateTime(
                                item.exit_time
                              )}
                            </td>


                            {/* ENTRY CAMERA */}

                            <td
                              style={
                                cellStyle
                              }
                            >
                              {getEntryCamera(
                                item
                              )}
                            </td>


                            {/* STATUS */}

                            <td
                              style={
                                cellStyle
                              }
                            >

                              <VehicleStatusBadge
                                exited={
                                  exited
                                }
                              />

                            </td>

                          </tr>

                        );

                      }
                    )

                  )}

                </tbody>

              </table>

            </div>


            {/* ================================================
                PAGINATION
                ================================================ */}

            <div
              style={{
                minHeight: 52,

                display: 'flex',
                alignItems: 'center',

                padding: '0 16px',

                borderTop:
                  '1px solid var(--line)'
              }}
            >

              <span
                style={{
                  fontSize: 11,

                  color:
                    'var(--tx-3)'
                }}
              >

                {
                  filteredSessions.length === 0

                    ? 'Showing 0 records'

                    : `Showing ${
                        (
                          currentPage - 1
                        ) *
                        PAGE_SIZE +
                        1
                      } to ${
                        Math.min(
                          currentPage *
                          PAGE_SIZE,
                          filteredSessions.length
                        )
                      } of ${
                        filteredSessions.length
                      } records`
                }

              </span>


              <div
                style={{
                  marginLeft: 'auto',

                  display: 'flex',

                  alignItems:
                    'center',

                  gap: 5
                }}
              >

                {/* PREVIOUS */}

                <button
                  type="button"

                  disabled={
                    currentPage <= 1
                  }

                  onClick={() =>
                    setPage(
                      Math.max(
                        1,
                        currentPage - 1
                      )
                    )
                  }

                  style={{
                    ...paginationButton,

                    opacity:
                      currentPage <= 1
                        ? 0.45
                        : 1,

                    cursor:
                      currentPage <= 1
                        ? 'default'
                        : 'pointer'
                  }}
                >
                  ‹
                </button>


                {/* PAGE NUMBERS */}

                {paginationPages.map(
                  number => (

                    <button
                      type="button"

                      key={number}

                      onClick={() =>
                        setPage(number)
                      }

                      style={{
                        ...paginationButton,

                        background:
                          currentPage ===
                          number
                            ? 'var(--ac)'
                            : 'var(--panel)',

                        color:
                          currentPage ===
                          number
                            ? '#fff'
                            : 'var(--tx-2)',

                        borderColor:
                          currentPage ===
                          number
                            ? 'var(--ac)'
                            : 'var(--line)'
                      }}
                    >
                      {number}
                    </button>

                  )
                )}


                {/* NEXT */}

                <button
                  type="button"

                  disabled={
                    currentPage >=
                    totalPages
                  }

                  onClick={() =>
                    setPage(
                      Math.min(
                        totalPages,
                        currentPage + 1
                      )
                    )
                  }

                  style={{
                    ...paginationButton,

                    opacity:
                      currentPage >=
                      totalPages
                        ? 0.45
                        : 1,

                    cursor:
                      currentPage >=
                      totalPages
                        ? 'default'
                        : 'pointer'
                  }}
                >
                  ›
                </button>

              </div>

            </div>

          </div>


          {/* ==================================================
              VEHICLE DETAILS

              IMPORTANT:
              This entire card exists ONLY after a row is clicked.
              ================================================== */}

          {selected && (

            <div
              style={{
                background:
                  'var(--panel)',

                border:
                  '1px solid var(--line)',

                borderRadius: 9,

                boxShadow:
                  'var(--shadow-sm)',

                overflow: 'hidden'
              }}
            >

              {/* DETAILS HEADER */}

              <div
                style={{
                  padding:
                    '18px 18px 15px',

                  fontSize: 15,
                  fontWeight: 650,

                  color:
                    'var(--tx)',

                  borderBottom:
                    '1px solid var(--line-soft)'
                }}
              >
                Vehicle Details
              </div>


              <div
                style={{
                  padding:
                    '14px 18px 20px'
                }}
              >

                {/* ============================================
                    REAL VEHICLE IMAGE ONLY

                    No placeholder/fake image.
                    ============================================ */}

                {(
                  selected.image_url ||
                  selected.snapshot_url ||
                  selected.thumbnail_url
                ) && (

                  <img
                    src={
                      selected.image_url ||
                      selected.snapshot_url ||
                      selected.thumbnail_url
                    }

                    alt="Vehicle"

                    style={{
                      width: '100%',
                      height: 175,

                      objectFit:
                        'cover',

                      borderRadius: 7,

                      marginBottom: 14,

                      background:
                        'var(--panel-2)'
                    }}
                  />

                )}


                {/* PLATE */}

                <VehicleDetailRow
                  label="Plate Number"

                  value={
                    getPlate(
                      selected
                    )
                  }

                  strong
                />


                {/* STATUS */}

                <div
                  style={{
                    display: 'flex',

                    alignItems:
                      'center',

                    justifyContent:
                      'space-between',

                    gap: 15,

                    padding:
                      '11px 0'
                  }}
                >

                  <span
                    style={{
                      color:
                        'var(--tx-3)',

                      fontSize: 11.5
                    }}
                  >
                    Status
                  </span>


                  <VehicleStatusBadge
                    exited={
                      isExited(
                        selected
                      )
                    }
                  />

                </div>


                {/* VEHICLE TYPE */}

                <VehicleDetailRow
                  label="Vehicle Type"

                  value={
                    getVehicleType(
                      selected
                    )
                  }
                />


                {/* ENTRY CAMERA */}

                <VehicleDetailRow
                  label="Entry Camera"

                  value={
                    getEntryCamera(
                      selected
                    )
                  }
                />


                {/* EXIT CAMERA */}

                <VehicleDetailRow
                  label="Exit Camera"

                  value={
                    getExitCamera(
                      selected
                    )
                  }
                />


                {/* ENTRY TIME */}

                <VehicleDetailRow
                  label="Entry Time"

                  value={
                    formatDateTime(
                      selected.entry_time
                    )
                  }
                />


                {/* EXIT TIME */}

                <VehicleDetailRow
                  label="Exit Time"

                  value={
                    formatDateTime(
                      selected.exit_time
                    )
                  }
                />


                {/* DURATION */}

                <VehicleDetailRow
                  label="Duration"

                  value={
                    formatDuration(
                      selected
                    )
                  }
                />

              </div>

            </div>

          )}

        </div>

      </div>

    );

  };


  /* ============================================================
     STATUS BADGE
     ============================================================ */

  function VehicleStatusBadge({
    exited
  }) {

    return (

      <span
        style={{
          display:
            'inline-flex',

          alignItems:
            'center',

          gap: 6,

          padding:
            '4px 8px',

          borderRadius: 6,

          background:
            exited
              ? 'rgba(67,133,99,.10)'
              : 'rgba(49,95,145,.09)',

          color:
            exited
              ? 'var(--ok)'
              : 'var(--ac)',

          fontSize: 10.5,
          fontWeight: 600
        }}
      >

        <span
          style={{
            width: 6,
            height: 6,

            borderRadius:
              '50%',

            background:
              exited
                ? 'var(--ok)'
                : 'var(--ac)'
          }}
        />

        {
          exited
            ? 'Exited'
            : 'Inside'
        }

      </span>

    );

  }


  /* ============================================================
     VEHICLE DETAIL ROW
     ============================================================ */

  function VehicleDetailRow({
    label,
    value,
    strong = false
  }) {

    return (

      <div
        style={{
          display: 'grid',

          gridTemplateColumns:
            '105px 1fr',

          gap: 12,

          alignItems: 'center',

          padding: '11px 0'
        }}
      >

        <span
          style={{
            color:
              'var(--tx-3)',

            fontSize: 11.5
          }}
        >
          {label}
        </span>


        <span
          style={{
            color:
              'var(--tx)',

            fontSize: 12,

            fontWeight:
              strong
                ? 650
                : 500,

            textAlign:
              'right',

            wordBreak:
              'break-word'
          }}
        >
          {value || '—'}
        </span>

      </div>

    );

  }


  /* ============================================================
     SHARED STYLES
     ============================================================ */

  const headerStyle = {

    padding:
      '13px 16px',

    textAlign:
      'left',

    color:
      'var(--tx-3)',

    fontSize: 10.5,

    fontWeight: 600,

    whiteSpace:
      'nowrap',

    borderBottom:
      '1px solid var(--line)'
  };


  const cellStyle = {

    padding:
      '13px 16px',

    color:
      'var(--tx-2)',

    fontSize: 11.5,

    whiteSpace:
      'nowrap',

    borderBottom:
      '1px solid var(--line-soft)'
  };


  const dateInputStyle = {

    width: '100%',

    height: 38,

    boxSizing:
      'border-box',

    padding:
      '0 9px',

    background:
      'var(--panel-2)',

    border:
      '1px solid var(--line)',

    borderRadius: 6,

    color:
      'var(--tx)',

    fontSize: 11.5,

    outline: 'none'
  };


  const primaryButtonStyle = {

    padding:
      '7px 14px',

    background:
      'var(--ac)',

    border: 'none',

    borderRadius: 6,

    color: '#fff',

    fontSize: 11.5,

    fontWeight: 600,

    cursor: 'pointer'
  };


  const secondaryButtonStyle = {

    padding:
      '7px 12px',

    background:
      'transparent',

    border:
      '1px solid var(--line)',

    borderRadius: 6,

    color:
      'var(--tx-2)',

    fontSize: 11.5,

    cursor: 'pointer'
  };


  const paginationButton = {

    minWidth: 28,
    height: 28,

    display: 'flex',

    alignItems:
      'center',

    justifyContent:
      'center',

    padding:
      '0 8px',

    background:
      'var(--panel)',

    border:
      '1px solid var(--line)',

    borderRadius: 5,

    color:
      'var(--tx-2)',

    fontSize: 11,

    cursor: 'pointer'
  };

  /* ============================================================
     EXPORT
     ============================================================ */

  window.VehicleEntryExit =
    VehicleEntryExit;

})();