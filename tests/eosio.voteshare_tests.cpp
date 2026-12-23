// The voter reward shares of an account that stops being a proxy while weight is still
// delegated to it, and the repair of rows that wax-3.4.0 left with a negative rate. The
// damaged states are produced by the code that was live on mainnet, not written by hand.

#include <boost/test/unit_test.hpp>
#include <cmath>
#include <eosio/chain/global_property_object.hpp>

#include "eosio.system_tester.hpp"

using namespace eosio_system;

struct eosio_voteshare_tester : eosio_system_tester {
   using eosio_system_tester::eosio_system_tester;

   const account_name honest    = "producvotera"_n;
   const account_name attacker  = "attacker1111"_n;
   const account_name producer  = "defproducera"_n;
   const account_name repairer  = "repairer1111"_n;   // any account: repairvoters needs no authority over the rows
   std::vector<account_name> throwaways;

   void upgrade() {
      set_code( config::system_account_name, contracts::system_wasm() );
      set_abi( config::system_account_name, contracts::system_abi().data() );
      load_abi();
      produce_block();
   }
   void load_abi() {
      const auto& accnt = control->db().get<account_object,by_name>( config::system_account_name );
      abi_def abi;
      BOOST_REQUIRE_EQUAL( abi_serializer::to_abi( accnt.abi, abi ), true );
      abi_ser.set_abi( abi, abi_serializer::create_yield_function( abi_serializer_max_time ) );
   }

   // One producer, an honest voter with 200M staked, an attacker with 50M, ten empty accounts.
   void setup_voters() {
      const asset large_asset = core_sym::from_string("80.0000");
      for( auto a : { producer, honest, attacker } ) {
         create_account_with_resources( a, config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, large_asset );
      }
      const asset repair_cpu = core_sym::from_string("100000.0000");
      create_account_with_resources( repairer, config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, repair_cpu );
      for( char c = 'a'; c <= 'j'; ++c ) {
         throwaways.emplace_back( std::string("throwaway11") + c );
         create_account_with_resources( throwaways.back(), config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, large_asset );
      }
      BOOST_REQUIRE_EQUAL( success(), regproducer( producer ) );
      produce_block( fc::hours(24) );
      BOOST_REQUIRE_EQUAL( success(), push_action( config::system_account_name, "setminbpvote"_n, mvo()("min", 1) ) );
      transfer( config::system_account_name, honest, core_sym::from_string("200000000.0000"), config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( honest, core_sym::from_string("100000000.0000"), core_sym::from_string("100000000.0000") ) );
      BOOST_REQUIRE_EQUAL( success(), vote( honest, { producer } ) );
      transfer( config::system_account_name, attacker, core_sym::from_string("50000000.0000"), config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( attacker, core_sym::from_string("25000000.0000"), core_sym::from_string("25000000.0000") ) );
      produce_block( fc::hours(24) );
   }

   action_result regproxy( account_name a, bool isproxy ) {
      return push_action( a, "regproxy"_n, mvo()("proxy", a)("isproxy", isproxy) );
   }
   action_result claim( account_name a ) {
      return push_action( a, "voterclaim"_n, mvo()("owner", a) );
   }
   action_result pause( bool paused ) {
      return push_action( config::system_account_name, "pausevclaims"_n, mvo()("paused", paused) );
   }
   action_result repair( const std::vector<account_name>& voters ) {
      return push_action( repairer, "repairvoters"_n, mvo()("voters", voters) );
   }

   // The sequence seen on mainnet on 2026-12-23: delegate to x, x unregisters, x votes, move on.
   void cycle_stake_through_throwaways() {
      for( auto x : throwaways ) {
         BOOST_REQUIRE_EQUAL( success(), regproxy( x, true ) );
         BOOST_REQUIRE_EQUAL( success(), vote( attacker, {}, x ) );
         BOOST_REQUIRE_EQUAL( success(), regproxy( x, false ) );
         BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
         produce_block();
      }
   }

   double rate( account_name a )  { return get_voter_info( a )["unpaid_voteshare_change_rate"].as_double(); }
   double share( account_name a ) { return get_voter_info( a )["unpaid_voteshare"].as_double(); }
   double total_rate()  { return get_global_state()["total_voteshare_change_rate"].as_double(); }
   double total_share() { return get_global_state()["total_unpaid_voteshare"].as_double(); }
   int64_t bucket()     { return get_global_state()["voters_bucket"].as<int64_t>(); }
   fc::time_point total_updated() { return get_global_state()["total_unpaid_voteshare_last_updated"].as<fc::time_point>(); }

   // The share of a row at the time the global total was last settled.
   double share_at_total( account_name a ) {
      const auto v = get_voter_info( a );
      return v["unpaid_voteshare"].as_double() + v["unpaid_voteshare_change_rate"].as_double()
             * double( ( total_updated() - v["unpaid_voteshare_last_updated"].as<fc::time_point>() ).count() / 1E6 );
   }
   std::vector<account_name> everyone() {
      std::vector<account_name> all = throwaways;
      all.push_back( honest );
      all.push_back( attacker );
      return all;
   }
   // The invariant every reward depends on: the globals are the sums over the voter rows.
   void require_totals_match_rows() {
      double rates = 0, shares = 0;
      for( auto a : everyone() ) {
         BOOST_REQUIRE( rate( a ) >= 0 );
         BOOST_REQUIRE( share( a ) >= 0 );
         rates  += rate( a );
         shares += share_at_total( a );
      }
      BOOST_TEST_REQUIRE( rates == total_rate() );
      BOOST_TEST_REQUIRE( shares == total_share() );
   }
   // A claim pays floor(bucket * own share / total share), computed here from the voter rows.
   void require_fair_claim( account_name claimer ) {
      const auto now   = control->pending_block_time();
      const auto at    = [&]( account_name a ) {
         const auto v = get_voter_info( a );
         return v["unpaid_voteshare"].as_double() + v["unpaid_voteshare_change_rate"].as_double()
                * double( ( now - v["unpaid_voteshare_last_updated"].as<fc::time_point>() ).count() / 1E6 );
      };
      double total = 0;
      for( auto a : everyone() ) total += at( a );
      const double own     = at( claimer );
      const asset  before  = get_balance( claimer );
      BOOST_REQUIRE_EQUAL( success(), claim( claimer ) );
      const int64_t reward = ( get_balance( claimer ) - before ).get_amount();
      const int64_t full   = bucket() + reward;    // the bucket after its fill, before the payout
      BOOST_REQUIRE( reward > 0 );
      const double exact   = double( full ) * ( own / total );
      BOOST_TEST_REQUIRE( std::abs( double( reward ) - std::floor( exact ) ) <= 1 );    // one unit of rounding
      require_totals_match_rows();
      produce_block();
   }
   // Moves to a few seconds before the falling total reaches zero.
   void advance_to_just_before_zero() {
      const double seconds_to_zero = total_share() / -total_rate();
      const auto   target = total_updated() + fc::microseconds( int64_t( ( seconds_to_zero - 5 ) * 1E6 ) );
      produce_block( target - control->head_block_time() );
   }
};

// A chain that has only ever run the code live on mainnet, so global.d does not exist.
struct eosio_voteshare_3_4_0_tester : eosio_voteshare_tester {
   eosio_voteshare_3_4_0_tester() : eosio_voteshare_tester( setup_level::core_token ) {
      set_code( config::system_account_name, contracts::util::system_wasm_deployed_3_4_0() );
      set_abi( config::system_account_name, contracts::util::system_abi_deployed_3_4_0().data() );
      load_abi();
      base_tester::push_action( config::system_account_name, "init"_n, config::system_account_name, mvo()("version", 0)("core", CORE_SYM_STR) );
      remaining_setup();
      setup_voters();
   }
};

BOOST_AUTO_TEST_SUITE(eosio_voteshare_tests)

// The attack against the code that was live: a fifth of the honest stake takes the whole bucket.
BOOST_FIXTURE_TEST_CASE( deployed_3_4_0_lets_one_claim_take_the_bucket, eosio_voteshare_3_4_0_tester ) try {
   cycle_stake_through_throwaways();
   BOOST_REQUIRE( rate( throwaways[0] ) < 0 );
   BOOST_REQUIRE( total_rate() < 0 );

   advance_to_just_before_zero();
   const asset before = get_balance( attacker );
   BOOST_REQUIRE_EQUAL( success(), claim( attacker ) );
   BOOST_REQUIRE_EQUAL( 0, bucket() );
   BOOST_REQUIRE( get_balance( attacker ) > before );
   BOOST_REQUIRE_EQUAL( 0, get_balance( "eosio.voters"_n ).get_amount() );
} FC_LOG_AND_RETHROW()

// The same sequence against this source leaves no negative rate and the invariant holds.
BOOST_FIXTURE_TEST_CASE( unregistered_proxy_keeps_only_its_own_weight, eosio_voteshare_tester, * boost::unit_test::tolerance(1e-10) ) try {
   setup_voters();
   cycle_stake_through_throwaways();
   for( auto x : throwaways ) {
      BOOST_REQUIRE_EQUAL( 0.0, rate( x ) );
   }
   require_totals_match_rows();

   // With stake of its own, the account earns on exactly that stake, whether or not it is a proxy
   // and however much is delegated to it.
   const auto x = throwaways.back();
   const auto own = core_sym::from_string("0.0003");
   transfer( config::system_account_name, x, own, config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( x, own, core_sym::from_string("0.0000") ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   BOOST_REQUIRE_EQUAL( success(), regproxy( x, true ) );
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   require_totals_match_rows();
   require_fair_claim( honest );
   require_fair_claim( attacker );
} FC_LOG_AND_RETHROW()

// Upgrade at the worst moment: nobody can claim at any stage of the repair, and afterwards every
// claim pays its share of a restored total.
BOOST_FIXTURE_TEST_CASE( repair_restores_the_totals, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   advance_to_just_before_zero();
   upgrade();

   const auto paused = wasm_assert_msg( "voter claims are paused" );
   BOOST_REQUIRE_EQUAL( paused, claim( attacker ) );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );
   BOOST_REQUIRE_EQUAL( paused, push_action( attacker, "claimgbmvote"_n, mvo()("owner", attacker) ) );
   BOOST_REQUIRE_EQUAL( error( "missing authority of eosio" ), push_action( attacker, "pausevclaims"_n, mvo()("paused", false) ) );

   // Undamaged and unknown accounts are not touched.
   const auto honest_row = get_voter_info( honest );
   const auto nothing    = wasm_assert_msg( "no damaged vote share to repair" );
   BOOST_REQUIRE_EQUAL( nothing, repair( { honest, attacker, "nosuchvoter1"_n } ) );

   // Seven of ten: the global rate is positive again, but the total still lacks what the other
   // three drained, so a claim here would overpay. Rows that need nothing and a duplicate are
   // mixed in.
   std::vector<account_name> first( throwaways.begin(), throwaways.begin() + 7 );
   first.push_back( honest );
   first.push_back( "nosuchvoter1"_n );
   first.push_back( throwaways[0] );
   BOOST_REQUIRE_EQUAL( success(), repair( first ) );
   BOOST_REQUIRE( total_rate() > 0 );
   BOOST_REQUIRE( total_share() < 0.9 * ( share_at_total( honest ) + share_at_total( attacker ) ) );
   BOOST_REQUIRE_EQUAL( paused, claim( attacker ) );

   BOOST_REQUIRE_EQUAL( success(), repair( { throwaways.begin() + 7, throwaways.end() } ) );
   BOOST_REQUIRE_EQUAL( nothing, repair( throwaways ) );
   REQUIRE_MATCHING_OBJECT( honest_row, get_voter_info( honest ) );
   require_totals_match_rows();
   BOOST_REQUIRE_EQUAL( paused, claim( attacker ) );

   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   produce_block( fc::hours(1) );
   require_fair_claim( attacker );
   require_fair_claim( honest );

   BOOST_REQUIRE_EQUAL( success(), pause( true ) );
   produce_block( fc::hours(25) );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );
} FC_LOG_AND_RETHROW()

// Claims are resumed in the upgrade transaction itself, before a single row is repaired. The
// contract still refuses them while the total rate is negative, and after that any share that is
// larger than the total, so no single claim can take the bucket however the repair is paced.
// A smaller claim made after the rate has turned positive and before the last row is repaired
// is still paid from a short total: the repair has to run to its end without a pause.
BOOST_FIXTURE_TEST_CASE( resumed_claims_wait_for_the_repair, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   advance_to_just_before_zero();
   upgrade();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );

   const int64_t pool = get_balance( "eosio.voters"_n ).get_amount();
   const auto negative_rate = wasm_assert_msg( "voter claims are paused: the total vote share rate is negative" );
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( attacker ) );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( honest ) );
   BOOST_REQUIRE_EQUAL( negative_rate, push_action( attacker, "claimgbmvote"_n, mvo()("owner", attacker) ) );

   // Four of ten: the rate is still negative.
   BOOST_REQUIRE_EQUAL( success(), repair( { throwaways.begin(), throwaways.begin() + 4 } ) );
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( honest ) );

   // Seven of ten: the rate is positive, the total is still smaller than the honest voter's share.
   BOOST_REQUIRE_EQUAL( success(), repair( { throwaways.begin() + 4, throwaways.begin() + 7 } ) );
   BOOST_REQUIRE( total_rate() > 0 );
   BOOST_REQUIRE( total_share() > 0 );
   BOOST_REQUIRE( total_share() < share_at_total( honest ) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "vote share exceeds the total vote share" ), claim( honest ) );
   BOOST_REQUIRE_EQUAL( pool, get_balance( "eosio.voters"_n ).get_amount() );

   // The smaller share is paid, and paid too much: its part of the short total, not of the sum
   // of the shares. This is what remains open until the last damaged row is repaired.
   const double  own      = share_at_total( attacker );
   const double  of_short = own / total_share();
   const double  of_sum   = own / ( own + share_at_total( honest ) );
   BOOST_REQUIRE( of_short > 1.2 * of_sum );
   const asset   before   = get_balance( attacker );
   BOOST_REQUIRE_EQUAL( success(), claim( attacker ) );
   const int64_t reward   = ( get_balance( attacker ) - before ).get_amount();
   const double  full     = double( bucket() + reward );
   BOOST_REQUIRE( reward > 1.2 * of_sum * full );
   BOOST_REQUIRE( reward < full );

   BOOST_REQUIRE_EQUAL( success(), repair( { throwaways.begin() + 7, throwaways.end() } ) );
   require_totals_match_rows();
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// The total has already passed zero when the upgrade lands: claims were failing, nothing is lost.
BOOST_FIXTURE_TEST_CASE( repair_after_the_total_went_negative, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   advance_to_just_before_zero();
   produce_block( fc::hours(6) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "no rewards available." ), claim( honest ) );
   upgrade();
   BOOST_REQUIRE_EQUAL( success(), repair( throwaways ) );
   require_totals_match_rows();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( honest );
   require_fair_claim( attacker );
} FC_LOG_AND_RETHROW()

// Damaged rows change before anyone repairs them: by voting again under either code, or by
// registering as a proxy again. Each ends with a share earned before the damage intact.
BOOST_FIXTURE_TEST_CASE( damaged_rows_that_changed_before_the_repair, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const auto x = throwaways[0], y = throwaways[1], z = throwaways[2], w = throwaways[3];
   const auto own = core_sym::from_string("1000.0000");
   for( auto a : { x, w } ) {
      transfer( config::system_account_name, a, own, config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( a, core_sym::from_string("500.0000"), core_sym::from_string("500.0000") ) );
      BOOST_REQUIRE_EQUAL( success(), vote( a, { producer } ) );
   }
   produce_block( fc::hours(24) );
   cycle_stake_through_throwaways();
   const double earned = share( x );
   BOOST_REQUIRE( earned > 0 );
   BOOST_REQUIRE( rate( x ) < 0 );
   produce_block( fc::hours(200) );

   // Voting again under the old code books the loss into the row: a negative share with a rate
   // that is zero (y, no stake) or positive (w, own stake). The global rate shows neither.
   BOOST_REQUIRE_EQUAL( success(), vote( y, { producer } ) );
   BOOST_REQUIRE( share( y ) < 0 );
   BOOST_REQUIRE_EQUAL( 0.0, rate( y ) );
   BOOST_REQUIRE_EQUAL( success(), vote( w, { producer } ) );
   BOOST_REQUIRE( share( w ) < 0 );
   BOOST_REQUIRE( rate( w ) > 0 );
   BOOST_REQUIRE_EQUAL( success(), regproxy( z, true ) );
   BOOST_REQUIRE( rate( z ) < 0 );
   const double w_rate    = rate( w );
   const auto   w_updated = get_voter_info( w )["unpaid_voteshare_last_updated"].as<fc::time_point>();
   produce_block( fc::hours(1) );

   upgrade();
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );    // heals itself
   BOOST_TEST_REQUIRE( earned == share( x ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );

   BOOST_REQUIRE_EQUAL( success(), repair( { throwaways.begin() + 1, throwaways.end() } ) );
   BOOST_REQUIRE_EQUAL( 0.0, share( y ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( z ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( w ) );
   // What w earned at its positive rate since it voted again is kept, only the loss is gone.
   const auto w_elapsed = get_voter_info( w )["unpaid_voteshare_last_updated"].as<fc::time_point>() - w_updated;
   BOOST_TEST_REQUIRE( w_rate * double( w_elapsed.count() / 1E6 ) == share( w ) );
   require_totals_match_rows();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( x );
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// Voters that were never damaged: the same history on the live code and on this source gives the
// same rows, the same totals and the same payout, bit for bit.
BOOST_AUTO_TEST_CASE( undamaged_voters_are_bit_identical_to_3_4_0 ) try {
   eosio_voteshare_3_4_0_tester live, fixed;
   fixed.upgrade();
   BOOST_REQUIRE_EQUAL( live.success(), fixed.pause( false ) );
   while( live.control->head_block_time() < fixed.control->head_block_time() ) live.produce_block();

   const auto proxy = live.throwaways[0];
   auto same = [&]() {
      BOOST_REQUIRE( live.control->head_block_time() == fixed.control->head_block_time() );
      for( auto a : { live.honest, live.attacker, proxy } ) {
         BOOST_REQUIRE_EQUAL( live.get_voter_info( a ).is_null(), fixed.get_voter_info( a ).is_null() );
         if( live.get_voter_info( a ).is_null() ) continue;    // the proxy, until it registers
         BOOST_REQUIRE_EQUAL( live.rate( a ),  fixed.rate( a ) );
         BOOST_REQUIRE_EQUAL( live.share( a ), fixed.share( a ) );
      }
      BOOST_REQUIRE_EQUAL( live.total_rate(),  fixed.total_rate() );
      BOOST_REQUIRE_EQUAL( live.total_share(), fixed.total_share() );
      BOOST_REQUIRE_EQUAL( live.bucket(),      fixed.bucket() );
   };
   auto both = [&]( auto&& step ) {
      BOOST_REQUIRE_EQUAL( live.success(), step( live ) );
      BOOST_REQUIRE_EQUAL( live.success(), step( fixed ) );
      live.produce_block( fc::hours(30) );
      fixed.produce_block( fc::hours(30) );
      same();
   };
   using T = eosio_voteshare_tester;
   both( []( T& t ) { return t.vote( t.attacker, { t.producer } ); } );
   both( [&]( T& t ) { return t.regproxy( proxy, true ); } );
   both( [&]( T& t ) { return t.vote( proxy, { t.producer } ); } );
   both( [&]( T& t ) { return t.vote( t.attacker, {}, proxy ); } );
   both( []( T& t ) { return t.unstake( t.honest, core_sym::from_string("1234.5678"), core_sym::from_string("0.0001") ); } );
   both( []( T& t ) { return t.claim( t.honest ); } );
   both( []( T& t ) { return t.claim( t.attacker ); } );
   both( []( T& t ) { return t.vote( t.attacker, { t.producer } ); } );
   both( []( T& t ) { return t.vote( t.honest, {} ); } );
   both( []( T& t ) { return t.claim( t.honest ); } );
   BOOST_REQUIRE_EQUAL( live.get_balance( live.honest ), fixed.get_balance( fixed.honest ) );
   BOOST_REQUIRE_EQUAL( live.get_balance( live.attacker ), fixed.get_balance( fixed.attacker ) );
} FC_LOG_AND_RETHROW()

// deploy/wax-3.4.2/propose.json, byte for byte, on a chain set up like mainnet: wax-3.4.0 as
// eosio, the eosio.msig build live since 2026-11-11, mainnet's chain parameters (inline actions
// limited to 300000 bytes, less than the WASM), eosio@active held by two of three admin accounts.
BOOST_FIXTURE_TEST_CASE( mainnet_proposals_deploy_the_upgrade, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const account_name proposer = "4tioi.waa"_n;
   const std::vector<account_name> admins = { "admin1.wax"_n, "admin2.wax"_n, "admin3.wax"_n };
   const std::string deployed = "0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952";

   cycle_stake_through_throwaways();
   produce_block( fc::hours(24) );

   const asset resources = core_sym::from_string("1000000.0000");
   create_account_with_resources( "eosio.msig"_n, config::system_account_name, core_sym::from_string("5000.0000"), false, resources, resources );
   base_tester::push_action( config::system_account_name, "setpriv"_n, config::system_account_name, mvo()("account", "eosio.msig")("is_priv", 1) );
   set_code( "eosio.msig"_n, contracts::util::msig_wasm_deployed_2026() );
   set_abi( "eosio.msig"_n, contracts::util::msig_abi_deployed().data() );
   for( auto a : admins ) {
      create_account_with_resources( a, config::system_account_name, core_sym::from_string("10.0000"), false, resources, resources );
   }
   create_account_with_resources( proposer, config::system_account_name, core_sym::from_string("10.0000"), false, resources, resources );
   BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, proposer, 600000 ) );
   produce_block();

   signed_transaction propose;
   const fc::variant proposals = fc::json::from_file( contracts::util::wax_3_4_2_proposals() );
   for( const auto& a : proposals["actions"].get_array() ) {
      propose.actions.push_back( a.as<action>() );
   }
   BOOST_REQUIRE_EQUAL( 2u, propose.actions.size() );

   // The last action of wax342 sets the parameters that are live on mainnet: start from them.
   transaction wax342;
   {
      const auto& data = propose.actions[1].data;
      fc::datastream<const char*> ds( data.data(), data.size() );
      account_name by, proposal_name;
      std::vector<permission_level> requested;
      fc::raw::unpack( ds, by );
      fc::raw::unpack( ds, proposal_name );
      fc::raw::unpack( ds, requested );
      fc::raw::unpack( ds, wax342 );
      BOOST_REQUIRE_EQUAL( 0u, ds.remaining() );
      BOOST_REQUIRE_EQUAL( proposer, by );
      BOOST_REQUIRE_EQUAL( "wax342"_n, proposal_name );
      BOOST_REQUIRE_EQUAL( 3u, requested.size() );
   }
   {
      signed_transaction trx;
      trx.actions.push_back( wax342.actions.back() );
      set_transaction_headers( trx );
      trx.sign( get_private_key( config::system_account_name, "active" ), control->get_chain_id() );
      push_transaction( trx );
      produce_block();
   }
   const auto inline_limit = [&] { return control->get_global_properties().configuration.max_inline_action_size; };
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );
   BOOST_REQUIRE( contracts::system_wasm().size() > inline_limit() );

   // From here nothing is signed for eosio: its active permission is two of the three admins.
   set_authority( config::system_account_name, config::active_name,
                  authority( 2, {}, { { { admins[0], config::active_name }, 1 }, { { admins[1], config::active_name }, 1 }, { { admins[2], config::active_name }, 1 } } ),
                  config::owner_name, { { config::system_account_name, config::active_name } }, { get_private_key( config::system_account_name, "active" ) } );
   produce_block();

   const auto code_hash = [&] { return control->db().get<account_metadata_object,by_name>( config::system_account_name ).code_hash.str(); };
   const std::string live = code_hash();
   BOOST_REQUIRE( live != deployed );

   set_transaction_headers( propose );
   propose.sign( get_private_key( proposer, "active" ), control->get_chain_id() );
   push_transaction( propose );
   produce_block();

   const auto msig = [&]( account_name actor, action_name act, const variant_object& data ) {
      base_tester::push_action( "eosio.msig"_n, act, actor, data );
      produce_block();
   };
   const auto exec = [&] { msig( proposer, "exec"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("executer", proposer) ); };

   // One approval is not enough, and a failed exec changes nothing.
   msig( admins[1], "approve"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("level", permission_level{ admins[1], config::active_name }) );
   BOOST_REQUIRE_EXCEPTION( exec(), eosio_assert_message_exception, eosio_assert_message_is( "transaction authorization failed" ) );
   BOOST_REQUIRE_EQUAL( live, code_hash() );
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );

   msig( admins[2], "approve"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("level", permission_level{ admins[2], config::active_name }) );
   exec();

   BOOST_REQUIRE_EQUAL( deployed, code_hash() );
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );
   BOOST_REQUIRE( get_row_by_account( "eosio.msig"_n, proposer, "proposal"_n, "code342"_n ).empty() );
   BOOST_REQUIRE( get_row_by_account( "eosio.msig"_n, proposer, "proposal"_n, "wax342"_n ).empty() );
   const auto claim_state = get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n );
   BOOST_REQUIRE_EQUAL( 1u, claim_state.size() );
   BOOST_REQUIRE_EQUAL( 0, claim_state[0] );    // pausevclaims(false) ran in the new code

   // The deployed code is the one that refuses claims until the rows are repaired.
   load_abi();
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "voter claims are paused: the total vote share rate is negative" ), claim( honest ) );
   BOOST_REQUIRE_EQUAL( success(), repair( throwaways ) );
   require_totals_match_rows();
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

BOOST_AUTO_TEST_SUITE_END()
