/* ============================================================
   Sentinel-AI — Security Dashboard
   Simple operational overview for security personnel
   ============================================================ */
const API_URL = window.BACKEND_URL || "http://localhost:8000";
(() => {

  const {
    useState,
    useEffect,
    useMemo
  } = React;


  /* ============================================================
     HELPERS
     ============================================================ */

  function isToday(value) {

    if (!value) return false;

    const d = new Date(value);
    const now = new Date();

    return (
      d.getFullYear() === now.getFullYear() &&
      d.getMonth() === now.getMonth() &&
      d.getDate() === now.getDate()
    );
  }


  /* ============================================================
     KPI CARD
     ============================================================ */

  function DashboardStatCard({
    icon,
    label,
    value,
    color,
    iconBg
  }) {

    return (

      <div
        style={{
          minHeight:126,

          display:'flex',
          alignItems:'center',
          gap:18,

          padding:'20px 22px',

          background:'var(--panel)',
          border:'1px solid var(--line)',
          borderRadius:10,

          boxShadow:'var(--shadow-md)'
        }}
      >

        <div
          style={{
            width:58,
            height:58,
            borderRadius:'50%',

            display:'flex',
            alignItems:'center',
            justifyContent:'center',

            background:iconBg,

            flex:'0 0 auto'
          }}
        >

          <Icon
            name={icon}
            size={26}
            style={{
              color
            }}
          />

        </div>


        <div>

          <div
            style={{
              fontSize:13,
              fontWeight:500,
              color:'var(--tx-2)',
              marginBottom:5
            }}
          >
            {label}
          </div>


          <div
            style={{
              fontSize:31,
              lineHeight:1,
              fontWeight:700,
              color
            }}
          >
            {value}
          </div>

        </div>

      </div>
    );
  }


  /* ============================================================
     TODAY ACTIVITY ROW
     ============================================================ */

  function ActivityRow({
    icon,
    label,
    value
  }) {

    return (

      <div
        style={{
          minHeight:66,

          display:'flex',
          alignItems:'center',
          gap:13,

          padding:'0 14px',

          borderBottom:'1px solid var(--line-soft)'
        }}
      >

        <Icon
          name={icon}
          size={20}
          style={{
            color:'var(--ac)'
          }}
        />


        <span
          style={{
            flex:1,
            fontSize:13,
            color:'var(--tx-2)'
          }}
        >
          {label}
        </span>


        <span
          style={{
            fontSize:18,
            fontWeight:700,
            color:'var(--tx)'
          }}
        >
          {value}
        </span>

      </div>

    );
  }


  /* ============================================================
     DASHBOARD
     ============================================================ */

  function Dashboard({
    notifications = [],
    cameras = [],
    onOpenLive
  }) {

    const safeCameras =
      Array.isArray(cameras)
        ? cameras
        : [];


    /* ------------------------------------------------------------
       VEHICLE SESSION DATA
       ------------------------------------------------------------ */

    const [vehicleSessions, setVehicleSessions] =
      useState([]);


    useEffect(() => {

      let mounted = true;


      const loadVehicleSessions = () => {

        fetch(
          `${API_URL}/api/vehicle-sessions?limit=500`
        )
        .then(res => {

          if (!res.ok) {
            throw new Error(
              `Vehicle sessions API returned ${res.status}`
            );
          }

          return res.json();

        })
        .then(data => {

          if (!mounted) return;

          const list =
            Array.isArray(data)
              ? data
              : (data.items || []);

          setVehicleSessions(list);

        })
        .catch(err => {

          console.error(
            'Unable to load vehicle sessions:',
            err
          );

        });

      };


      loadVehicleSessions();


      const timer =
        setInterval(
          loadVehicleSessions,
          5000
        );


      return () => {

        mounted = false;
        clearInterval(timer);

      };

    }, []);



    /* ------------------------------------------------------------
       CAMERA STATS
       ------------------------------------------------------------ */

    const totalCameras =
      safeCameras.length;


    const offlineCameras =
      safeCameras.filter(
        cam =>
          String(
            cam.status || ''
          ).toLowerCase() === 'offline'
      ).length;


    const onlineCameras =
      totalCameras - offlineCameras;



    /* ------------------------------------------------------------
       ALERT STATS
       ------------------------------------------------------------ */

    const activeAlerts =
      notifications.filter(
        item =>
          item &&
          item.read === false
      ).length;



    /* ------------------------------------------------------------
       TODAY'S ACTIVITY
       ------------------------------------------------------------ */

    const vehiclesEnteredToday =
      useMemo(() => {

        return vehicleSessions.filter(
          session =>
            isToday(session.entry_time)
        ).length;

      }, [vehicleSessions]);


    const vehiclesExitedToday =
      useMemo(() => {

        return vehicleSessions.filter(
          session =>
            isToday(session.exit_time)
        ).length;

      }, [vehicleSessions]);


    const notificationsToday =
      useMemo(() => {

        return notifications.filter(
          item =>
            isToday(
              item?.inc?.ts
            )
        ).length;

      }, [notifications]);



    /* ------------------------------------------------------------
       LIVE CAMERA PREVIEW
       ------------------------------------------------------------ */

    const previewCameras =
      safeCameras.slice(0, 6);



    return (

      <div
        style={{
          width:'100%',
          height:'100%',

          overflowY:'auto',

          background:'var(--bg-0)',

          padding:'28px 32px 34px',

          boxSizing:'border-box'
        }}
      >


        {/* ========================================================
            PAGE HEADER
            ======================================================== */}

        <div
          style={{
            marginBottom:22
          }}
        >

          <h1
            style={{
              margin:0,

              fontSize:27,
              fontWeight:700,

              color:'var(--tx)'
            }}
          >
            Dashboard
          </h1>


          <p
            style={{
              margin:'6px 0 0',

              fontSize:13,
              color:'var(--tx-3)'
            }}
          >
            Quick overview of cameras, alerts, and daily activity.
          </p>

        </div>



        {/* ========================================================
            KPI CARDS
            ======================================================== */}

        <div
          style={{
            display:'grid',

            gridTemplateColumns:
              'repeat(4, minmax(0, 1fr))',

            gap:16,

            marginBottom:22
          }}
        >


          <DashboardStatCard
            icon="camera"
            label="Total Cameras"
            value={totalCameras}
            color="var(--ac)"
            iconBg="rgba(49,95,145,.10)"
          />


          <DashboardStatCard
            icon="signal"
            label="Online"
            value={onlineCameras}
            color="var(--ok)"
            iconBg="rgba(67,133,99,.12)"
          />


          <DashboardStatCard
            icon="camera"
            label="Offline"
            value={offlineCameras}
            color="var(--fire)"
            iconBg="rgba(178,83,83,.12)"
          />


          <DashboardStatCard
            icon="bell"
            label="Active Alerts"
            value={activeAlerts}
            color="var(--ppe)"
            iconBg="rgba(168,121,52,.14)"
          />


        </div>



        {/* ========================================================
            BOTTOM AREA
            ======================================================== */}

        <div
          style={{
            display:'grid',

            gridTemplateColumns:
              '340px minmax(0, 1fr)',

            gap:18,

            alignItems:'stretch'
          }}
        >


          {/* ======================================================
              TODAY'S ACTIVITY
              ====================================================== */}

          <div
            style={{
              background:'var(--panel)',

              border:'1px solid var(--line)',
              borderRadius:10,

              overflow:'hidden',

              boxShadow:'var(--shadow-md)'
            }}
          >


            <div
              style={{
                minHeight:58,

                display:'flex',
                alignItems:'center',
                gap:10,

                padding:'0 17px',

                borderBottom:
                  '1px solid var(--line)'
              }}
            >

              <Icon
                name="calendar"
                size={19}
                style={{
                  color:'var(--ac)'
                }}
              />


              <span
                style={{
                  fontSize:14,
                  fontWeight:650,
                  color:'var(--tx)'
                }}
              >
                Today's Activity
              </span>

            </div>



            <ActivityRow
              icon="car"
              label="Vehicles Entered"
              value={vehiclesEnteredToday}
            />


            <ActivityRow
              icon="car"
              label="Vehicles Exited"
              value={vehiclesExitedToday}
            />


            <ActivityRow
              icon="bell"
              label="Notifications Raised"
              value={notificationsToday}
            />


          </div>



          {/* ======================================================
              LIVE OVERVIEW
              ====================================================== */}

          <div
            style={{
              background:'var(--panel)',

              border:'1px solid var(--line)',
              borderRadius:10,

              padding:16,

              boxShadow:'var(--shadow-md)'
            }}
          >


            {/* Header */}

            <div
              style={{
                display:'flex',
                alignItems:'center',

                marginBottom:14
              }}
            >

              <span
                style={{
                  fontSize:14,
                  fontWeight:650,
                  color:'var(--tx)'
                }}
              >
                Live Overview
              </span>


              <button
                onClick={() => {
                  if (onOpenLive) {
                    onOpenLive();
                  }
                }}
                style={{
                  marginLeft:'auto',

                  display:'flex',
                  alignItems:'center',
                  gap:5,

                  color:'var(--ac)',

                  fontSize:12.5,
                  fontWeight:500
                }}
              >

                View All Cameras

                <Icon
                  name="chevright"
                  size={15}
                />

              </button>

            </div>



            {/* Cameras */}

            {previewCameras.length > 0 ? (

              <div
                style={{
                  display:'grid',

                  gridTemplateColumns:
                    'repeat(3, minmax(0, 1fr))',

                  gap:12
                }}
              >

                {previewCameras.map(cam => (

                  <div
                    key={cam.id}

                    style={{
                      aspectRatio:'16/9',
                      minWidth:0
                    }}
                  >

                    <CameraTile
                      cam={cam}
                      detect={false}
                    />

                  </div>

                ))}

              </div>

            ) : (

              <div
                style={{
                  minHeight:280,

                  display:'flex',
                  flexDirection:'column',

                  alignItems:'center',
                  justifyContent:'center',

                  gap:8,

                  color:'var(--tx-3)'
                }}
              >

                <Icon
                  name="camera"
                  size={25}
                />


                <span
                  style={{
                    fontSize:12.5
                  }}
                >
                  No cameras available
                </span>

              </div>

            )}


          </div>


        </div>


      </div>
    );
  }


  /* ============================================================
     EXPORT
     ============================================================ */

  window.TabDashboard = Dashboard;
  window.Dashboard = Dashboard;

})();